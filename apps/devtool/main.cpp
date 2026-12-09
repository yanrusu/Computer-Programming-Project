// B 自己測試用的 console 工具（ttp_dev），不是正式的介面。
// 用真的公車、YouBike、街道資料，測 TransitRouter 和 Planner（D1～D4）。
//
// 跟正式的 console（ttp）不一樣：不經過 TripSession，直接呼叫底下的模組，方便單獨測某一步。
//   - 地點：DataStore::loadAll 讀 data/csv/places.csv 和 origins.csv
//   - 分數：用 Recommender::score（評分 × 10 ＋ MBTI ＋ 興趣），可以用 score 指令手動蓋掉
//   - 車資：還沒有票價表，公車都是 0 元
//
// 在專案根目錄執行：./build/ttp_dev
// 打 help 看指令。

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "cost/cost_calculator.h"
#include "data/data_store.h"
#include "planner/planner.h"
#include "recommend/recommender.h"
#include "street/street_router.h"
#include "transit/transit_router.h"

using namespace std;

// ---------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------

// 分鐘 → "09:30"
static string hm(int m) {
    char text[16];
    snprintf(text, sizeof(text), "%02d:%02d", m / 60, m % 60);
    return text;
}

// "9:30" → 570，看不懂回傳 -1
static int parseTime(const string& t) {
    size_t colon = t.find(':');
    try {
        if (colon == string::npos) return stoi(t) * 60;          // 只打 "9" 當成 9:00
        return stoi(t.substr(0, colon)) * 60 + stoi(t.substr(colon + 1));
    } catch (...) {
        return -1;
    }
}

static vector<string> words(const string& line) {
    vector<string> w;
    string x;
    stringstream ss(line);
    while (ss >> x) w.push_back(x);
    return w;
}

static const char* DAY_NAMES[7] = {"日", "一", "二", "三", "四", "五", "六"};

// 7 類興趣的簡稱，景點清單用。順序跟 types.h 一樣：
//   藝文展覽與建築美學、在地美食與夜市小吃、文創聚落與手作體驗、山林自然與海景夕陽、
//   百貨購物與商圈逛街、單車騎行與動態體驗、慢活放空與溫泉療癒
static const char* catNames[7] = {"藝", "食", "創", "自", "購", "車", "慢"};

// ---------------------------------------------------------------
// 分數：照 Recommender::score 算，用 score 指令手動改過的就用改過的
// ---------------------------------------------------------------
class DevScores : public Recommender {
public:
    DevScores(const DataStore& data) : Recommender(data) {}
    double score(const Place& p, const TripRequest& req, const Settings& s) const override {
        auto it = fixed_.find(p.id);
        if (it != fixed_.end()) return it->second;
        return Recommender::score(p, req, s);
    }
    void set(int id, double v) { fixed_[id] = v; }
    void reset(int id) { fixed_.erase(id); }

private:
    map<int, double> fixed_;   // 手動改過的分數
};

// ---------------------------------------------------------------
// 整個工具的狀態
// ---------------------------------------------------------------
struct Dev {
    DataStore data;
    StreetRouter street;
    CostCalculator cost;
    TransitRouter transit;
    DevScores* rec = nullptr;
    Planner* planner = nullptr;
    TripRequest req;
    Settings s;

    // 名稱或編號 → 編號。找不到或有好幾個符合時回傳 -1
    int resolve(const string& token) {
        bool digits = !token.empty();
        for (char ch : token) digits = digits && isdigit((unsigned char)ch);
        int n = (int)data.places().size();
        if (digits) {
            int id = stoi(token);
            if (id >= 0 && id < n) return id;
            cout << "沒有編號 " << token << "\n";
            return -1;
        }
        vector<int> hits;
        for (int i = 0; i < n; i++) {
            if (data.place(i).name == token) return i;           // 完全一樣直接用
            if (data.place(i).name.find(token) != string::npos) hits.push_back(i);
        }
        if (hits.size() == 1) return hits[0];
        if (hits.empty()) cout << "找不到「" << token << "」\n";
        else {
            cout << "「" << token << "」有好幾個：";
            for (int h : hits) cout << " " << h << "." << data.place(h).name;
            cout << "\n";
        }
        return -1;
    }

    string name(int id) const { return id < 0 ? "（沒有）" : data.place(id).name; }

    // 這一天去不去得了（開放時間跟使用者時間重疊夠待一次）
    bool canVisit(int id) const {
        const Place& p = data.place(id);
        int o = p.openMin[req.weekday], c = p.closeMin[req.weekday];
        if (o < 0) return false;
        int overlap = min(c, req.endMin) - max(o, req.startMin);
        return overlap >= (int)(p.stayMin * s.paceFactor);
    }

    // 每次查之前把日期、交通選項告訴 TransitRouter（會清掉記住的車程）
    void sync() {
        transit.setDay(req.weekday, req.isHoliday);
        transit.setOptions(req, s);
    }
};

// ---------------------------------------------------------------
// 印出來
// ---------------------------------------------------------------
static void printLeg(const Leg& leg) {
    if (leg.segments.empty()) {
        cout << "      （到不了，或同一個地點）\n";
        return;
    }
    for (const Segment& sg : leg.segments) {
        string mode = sg.mode == "walk" ? "走路" : sg.mode == "bike" ? "YouBike" : sg.mode == "bus" ? "公車" : sg.mode;
        printf("      %s-%s  %-7s %s%s → %s  （%d 分", hm(sg.departMin).c_str(), hm(sg.arriveMin).c_str(),
               mode.c_str(), sg.mode == "bus" ? (sg.lineName + "  ").c_str() : "",
               sg.fromName.c_str(), sg.toName.c_str(), sg.arriveMin - sg.departMin);
        if (sg.mode == "bus") printf("，%d 元", sg.fare);
        printf("）\n");
    }
}

// 印一份排好的行程，交通用 travelDetail 補上
static void printStops(Dev& dev, const vector<ItineraryStop>& stops, bool withLegs) {
    int lastPlace = -1;
    int fare = 0, ticket = 0, meal = 0;
    for (size_t i = 0; i < stops.size(); i++) {
        const ItineraryStop& st = stops[i];
        if (withLegs && st.placeId >= 0 && lastPlace >= 0 && i > 0) {
            int from = lastPlace;
            int depart = stops[i - 1].departMin;           // 前一站（可能是吃飯）離開的時間
            Leg leg = dev.transit.travelDetail(from, st.placeId, depart);
            printLeg(leg);
            fare += leg.fare;
        }
        string label;
        if (st.kind == ItineraryStop::Meal) {
            label = st.isDinner ? "晚餐（在上一站附近吃）" : "午餐（在上一站附近吃）";
            meal += dev.s.lunchCost;
        } else {
            label = dev.name(st.placeId);
            if (st.kind == ItineraryStop::Start) label += "（起點）";
            if (st.kind == ItineraryStop::End) label += "（終點）";
            if (st.kind == ItineraryStop::Spot) ticket += dev.data.place(st.placeId).ticket;
        }
        string wait;
        if (st.startMin > st.arriveMin)
            wait = "  等 " + to_string(st.startMin - st.arriveMin) +
                   (st.kind == ItineraryStop::Meal ? " 分到用餐時段" : " 分開門");
        if (st.kind == ItineraryStop::Start)
            printf("%s        出發  %s\n", hm(st.departMin).c_str(), label.c_str());
        else if (st.kind == ItineraryStop::End)
            printf("%s        到達  %s\n", hm(st.arriveMin).c_str(), label.c_str());
        else
            printf("%s～%s  %s%s\n", hm(st.startMin).c_str(), hm(st.departMin).c_str(), label.c_str(), wait.c_str());
        if (st.placeId >= 0) lastPlace = st.placeId;
    }
    if (withLegs)
        printf("費用：車資 %d（票價表還沒做，公車都是 0）＋門票 %d＋餐費 %d＝%d 元\n", fare, ticket, meal,
               fare + ticket + meal);
}

static void printConflicts(Dev& dev, const vector<Conflict>& cs) {
    const char* typeName[4] = {"時間不夠", "開放時段撞在一起", "超過預算", "沒時間吃飯"};
    for (const Conflict& c : cs) {
        cout << "  ✗ " << typeName[c.type] << "：" << c.message;
        if (!c.places.empty()) {
            cout << "（";
            for (size_t k = 0; k < c.places.size(); k++) cout << (k ? "、" : "") << dev.name(c.places[k]);
            cout << "）";
        }
        cout << "\n";
    }
}

static void printSettings(Dev& dev) {
    const TripRequest& r = dev.req;
    const Settings& s = dev.s;
    printf("日期：星期%s%s   時間：%s～%s\n", DAY_NAMES[r.weekday], r.isHoliday ? "（假日班表）" : "（平日班表）",
           hm(r.startMin).c_str(), hm(r.endMin).c_str());
    printf("起點：%s   終點：%s\n", dev.name(r.startPlace).c_str(),
           r.endPlace < 0 ? "（不回起點，結束在最後一站）" : dev.name(r.endPlace).c_str());
    printf("公車：%s   YouBike：%s   步調 ×%.2f   吃飯：%s   預算：%s\n", r.allowBus ? "可" : "不可",
           r.allowBike ? "可" : "不可", s.paceFactor, s.ignoreMeal ? "不吃" : "要吃",
           r.budget < 0 ? "不限" : (to_string(r.budget) + " 元").c_str());
    cout << "MBTI：" << (r.mbti.empty() ? "（沒填）" : r.mbti);
    cout << "   興趣：";
    bool any = false;
    for (int k = 0; k < 7; k++) {
        if (r.interest[k] > 0) cout << " " << catNames[k] << r.interest[k], any = true;
    }
    if (!any) cout << "（沒填，每類都當 " << s.defaultInterest << "）";
    cout << "\n一定要去：";
    for (int id : r.mustGo) cout << " " << id << "." << dev.name(id);
    cout << "\n不想去：";
    for (int id : r.dontGo) cout << " " << id << "." << dev.name(id);
    cout << "\n";
}

static void printPlaces(Dev& dev) {
    printf("編號  分數  停留  門票  星期%s開放時間   類別  名稱\n", DAY_NAMES[dev.req.weekday]);
    for (const Place& p : dev.data.places()) {
        int d = dev.req.weekday;
        string open = p.openMin[d] < 0 ? "公休       " : hm(p.openMin[d]) + "-" + hm(p.closeMin[d]);
        string cats;
        for (int k = 0; k < 7; k++)
            if (p.category[k]) cats += catNames[k];
        printf("%3d  %5.1f  %3d  %4d  %s  %-8s %s%s\n", p.id, dev.rec->score(p, dev.req, dev.s), p.stayMin,
               p.ticket, open.c_str(), cats.c_str(), p.name.c_str(),
               !p.isSpot ? "  （起點用，不是景點）" : dev.canVisit(p.id) ? "" : "  （今天去不了）");
    }
}

static void printHelp() {
    cout <<
R"(查看
  places                    列出景點（編號、分數、今天的開放時間）
  show                      目前的設定
設定（改了會清掉記住的車程）
  day <0-6> [holiday]       星期幾（0 是星期日），加 holiday 用假日班表
  time 9:00 18:00           出發、結束時間
  start <景點>              起點（打編號或名稱的一部分）
  end <景點|none>           終點，none 表示結束在最後一站
  bus on|off   bike on|off  能不能搭公車、騎 YouBike
  pace 0.75|1|1.25          步調（緊湊／普通／悠閒）
  meal on|off               要不要排吃飯
  budget <元|none>          預算
  must <景點...>            加入一定要去     unmust <景點...>  拿掉
  dont <景點...>            加入不想去       undont <景點...>  拿掉
  score <景點> <分|auto>    手動改景點分數，auto 改回照公式算
  mbti <型|none>            MBTI，例如 mbti INFP
  like <1-7> <0-3>          興趣強度（1 藝文 2 美食 3 文創 4 自然 5 購物 6 單車 7 慢活）
測試
  go <A> <B> [9:30]         TransitRouter：A 到 B 怎麼搭（預設用出發時間）
  check <景點|L|D ...>      D1：照這個順序走走看，L 是午餐、D 是晚餐（起點終點自動加）
  meals                     D2：這次要吃哪幾餐
  mustgo                    D4：一定要去的排不排得下、最早幾點結束
  plan                      D4 → 貪婪 → ILS，印出整份行程和交通
  greedy                    只跑到貪婪（不跑 ILS）
其他
  help    quit
)";
}

// ---------------------------------------------------------------
// 排行程：D4 → 貪婪 →（ILS）
// ---------------------------------------------------------------
static void runPlan(Dev& dev, bool withIls) {
    dev.sync();
    auto t0 = chrono::steady_clock::now();
    MustGoCheck mc = dev.planner->mustGoCheck(dev.req, dev.s);
    auto t1 = chrono::steady_clock::now();
    if (!mc.ok) {
        printf("D4：一定要去的排不下（%.2f 秒）\n", chrono::duration<double>(t1 - t0).count());
        printConflicts(dev, mc.conflicts);
        return;
    }

    // 候選：今天去得了、不是起點終點、不在一定要去和不想去裡的，照分數取前 candidateCount 個
    vector<int> cand;
    for (const Place& p : dev.data.places()) {
        int id = p.id;
        if (id == dev.req.startPlace || id == dev.req.endPlace) continue;
        if (dev.req.mustGo.count(id) || dev.req.dontGo.count(id)) continue;
        if (!p.isSpot || !dev.canVisit(id)) continue;
        cand.push_back(id);
    }
    sort(cand.begin(), cand.end(), [&](int a, int b) {
        double sa = dev.rec->score(dev.data.place(a), dev.req, dev.s);
        double sb = dev.rec->score(dev.data.place(b), dev.req, dev.s);
        if (sa != sb) return sa > sb;
        return dev.data.place(a).rating > dev.data.place(b).rating;
    });
    if ((int)cand.size() > dev.s.candidateCount) cand.resize(dev.s.candidateCount);

    Itinerary g = dev.planner->greedy(mc.bestOrder, cand, dev.req, dev.s);
    auto t2 = chrono::steady_clock::now();
    printf("D4 %.2f 秒（最早 %s 結束）　貪婪 %.1f 分，%.2f 秒", chrono::duration<double>(t1 - t0).count(),
           hm(mc.earliestEnd).c_str(), g.totalScore, chrono::duration<double>(t2 - t1).count());
    Itinerary best = g;
    if (withIls) {
        best = dev.planner->ils(mc.bestOrder, cand, dev.req, dev.s);
        auto t3 = chrono::steady_clock::now();
        printf("　ILS %.1f 分，%.2f 秒", best.totalScore, chrono::duration<double>(t3 - t2).count());
    }
    printf("\n候選 %d 個\n\n", (int)cand.size());
    printStops(dev, best.stops, true);
    for (const string& w : best.warnings) cout << "  ! " << w << "\n";
}

// ---------------------------------------------------------------
// 讀指令
// ---------------------------------------------------------------
static bool parseOnOff(const vector<string>& w, bool& target) {
    if (w.size() < 2 || (w[1] != "on" && w[1] != "off")) {
        cout << "要打 on 或 off\n";
        return false;
    }
    target = (w[1] == "on");
    return true;
}

// 指令後面的景點全部換成編號，有一個找不到就回傳 false
static bool resolveAll(Dev& dev, const vector<string>& w, size_t from, vector<int>& ids) {
    for (size_t i = from; i < w.size(); i++) {
        int id = dev.resolve(w[i]);
        if (id < 0) return false;
        ids.push_back(id);
    }
    return true;
}

static void handle(Dev& dev, const vector<string>& w) {
    const string& cmd = w[0];
    TripRequest& r = dev.req;
    Settings& s = dev.s;
    vector<int> ids;

    if (cmd == "help" || cmd == "h" || cmd == "?") printHelp();
    else if (cmd == "places" || cmd == "p") printPlaces(dev);
    else if (cmd == "show") printSettings(dev);
    else if (cmd == "day" && w.size() >= 2) {
        int d = atoi(w[1].c_str());
        if (d < 0 || d > 6) { cout << "星期要 0～6\n"; return; }
        r.weekday = d;
        r.isHoliday = (w.size() >= 3 && w[2] == "holiday");
        printSettings(dev);
    } else if (cmd == "time" && w.size() >= 3) {
        int a = parseTime(w[1]), b = parseTime(w[2]);
        if (a < 0 || b < 0 || a >= b) { cout << "時間看不懂，例如 time 9:00 18:00\n"; return; }
        r.startMin = a;
        r.endMin = b;
        printSettings(dev);
    } else if (cmd == "start" && w.size() >= 2) {
        int id = dev.resolve(w[1]);
        if (id >= 0) r.startPlace = id, printSettings(dev);
    } else if (cmd == "end" && w.size() >= 2) {
        if (w[1] == "none") r.endPlace = -1, printSettings(dev);
        else {
            int id = dev.resolve(w[1]);
            if (id >= 0) r.endPlace = id, printSettings(dev);
        }
    } else if (cmd == "bus") { if (parseOnOff(w, r.allowBus)) printSettings(dev); }
    else if (cmd == "bike") { if (parseOnOff(w, r.allowBike)) printSettings(dev); }
    else if (cmd == "meal") {
        bool on;
        if (parseOnOff(w, on)) s.ignoreMeal = !on, printSettings(dev);
    } else if (cmd == "pace" && w.size() >= 2) {
        s.paceFactor = atof(w[1].c_str());
        printSettings(dev);
    } else if (cmd == "budget" && w.size() >= 2) {
        r.budget = (w[1] == "none") ? -1 : atoi(w[1].c_str());
        printSettings(dev);
    } else if (cmd == "must" || cmd == "unmust" || cmd == "dont" || cmd == "undont") {
        if (!resolveAll(dev, w, 1, ids)) return;
        for (int id : ids) {
            if (cmd == "must") r.mustGo.insert(id), r.dontGo.erase(id);
            if (cmd == "unmust") r.mustGo.erase(id);
            if (cmd == "dont") r.dontGo.insert(id), r.mustGo.erase(id);
            if (cmd == "undont") r.dontGo.erase(id);
        }
        printSettings(dev);
    } else if (cmd == "score" && w.size() >= 3) {
        int id = dev.resolve(w[1]);
        if (id < 0) return;
        if (w[2] == "auto") dev.rec->reset(id), printf("%s 改回照公式算\n", dev.name(id).c_str());
        else dev.rec->set(id, atof(w[2].c_str())), printf("%s 改成 %.1f 分\n", dev.name(id).c_str(), atof(w[2].c_str()));
    } else if (cmd == "mbti" && w.size() >= 2) {
        string a = (w[1] == "none") ? "" : w[1];
        for (char& ch : a) ch = toupper((unsigned char)ch);
        if (!a.empty() && Recommender::mbtiLikes(a).empty()) {
            cout << "MBTI 要是 16 型之一，例如 INFP\n";
            return;
        }
        r.mbti = a;
        printSettings(dev);
    } else if (cmd == "like" && w.size() >= 3) {
        int k = atoi(w[1].c_str()), v = atoi(w[2].c_str());
        if (k < 1 || k > 7 || v < 0 || v > 3) { cout << "要打 like <1-7> <0-3>\n"; return; }
        r.interest[k - 1] = v;
        printSettings(dev);
    } else if (cmd == "go" && w.size() >= 3) {
        int a = dev.resolve(w[1]), b = dev.resolve(w[2]);
        if (a < 0 || b < 0) return;
        int t = (w.size() >= 4) ? parseTime(w[3]) : r.startMin;
        if (t < 0) { cout << "時間看不懂\n"; return; }
        dev.sync();
        auto t0 = chrono::steady_clock::now();
        TravelInfo info = dev.transit.travel(a, b, t);
        Leg leg = dev.transit.travelDetail(a, b, t);
        auto t1 = chrono::steady_clock::now();
        printf("%s → %s，星期%s %s 出發：", dev.name(a).c_str(), dev.name(b).c_str(), DAY_NAMES[r.weekday], hm(t).c_str());
        if (!info.reachable) printf("到不了\n");
        else printf("travel 說 %d 分、%d 元；travelDetail %s 到（%.3f 秒）\n", info.minutes, info.fare,
                    hm(leg.arriveMin).c_str(), chrono::duration<double>(t1 - t0).count());
        printLeg(leg);
    } else if (cmd == "check") {
        vector<ItineraryStop> order;
        ItineraryStop st;
        st.kind = ItineraryStop::Start;
        st.placeId = r.startPlace;
        order.push_back(st);
        for (size_t i = 1; i < w.size(); i++) {
            ItineraryStop x;
            if (w[i] == "L" || w[i] == "D") {
                x.kind = ItineraryStop::Meal;
                x.isDinner = (w[i] == "D");
            } else {
                x.kind = ItineraryStop::Spot;
                x.placeId = dev.resolve(w[i]);
                if (x.placeId < 0) return;
            }
            order.push_back(x);
        }
        if (r.endPlace >= 0) {
            ItineraryStop e;
            e.kind = ItineraryStop::End;
            e.placeId = r.endPlace;
            order.push_back(e);
        }
        dev.sync();
        CheckResult cr = dev.planner->check(order, r, s);
        printf("D1：%s", cr.ok ? "走得完" : "走不完");
        if (!cr.ok) printf("——%s", cr.reason.c_str());
        printf("（%s 結束，花 %d 元）\n", hm(cr.endMin).c_str(), cr.cost);
        printStops(dev, cr.timed, cr.ok);
    } else if (cmd == "meals") {
        vector<ItineraryStop> m = dev.planner->mealSlots(r, s);
        if (m.empty()) cout << "D2：不用吃飯（沒跨過用餐時段 60 分鐘，或選了不吃）\n";
        for (const ItineraryStop& x : m) cout << "D2：要吃" << (x.isDinner ? "晚餐" : "午餐") << "\n";
    } else if (cmd == "mustgo") {
        dev.sync();
        MustGoCheck mc = dev.planner->mustGoCheck(r, s);
        printf("D4：%s，最早 %s 結束，最少花 %d 元\n", mc.ok ? "排得下" : "排不下", hm(mc.earliestEnd).c_str(), mc.minCost);
        printConflicts(dev, mc.conflicts);
        if (mc.ok) printStops(dev, mc.bestOrder, false);
    } else if (cmd == "plan") runPlan(dev, true);
    else if (cmd == "greedy") runPlan(dev, false);
    else cout << "看不懂「" << cmd << "」，打 help 看指令\n";
}

int main() {
    string csvDir = "data/csv";

    Dev dev;
    if (!dev.data.loadAll(csvDir)) {
        cout << "讀不到地點：" << dev.data.error() << "\n（要在專案根目錄執行）\n";
        return 1;
    }
    int spotCount = 0;                               // 景點有幾個（起點用的地點接在後面）
    for (const Place& p : dev.data.places()) {
        if (p.isSpot) spotCount++;
    }
    printf("讀了 %d 個景點、%d 個起點用的地點（編號 %d 起）\n", spotCount,
           (int)dev.data.places().size() - spotCount, spotCount);

    cout << "讀街道、建交通圖……（第一次或景點有改要 20 秒左右，之後讀快取）\n";
    auto t0 = chrono::steady_clock::now();
    if (!dev.street.load(csvDir)) {
        cout << "讀不到街道，要在專案根目錄執行\n";
        return 1;
    }
    if (!dev.transit.build(dev.data, dev.street, dev.cost, csvDir)) {
        cout << "交通圖建不起來\n";
        return 1;
    }
    printf("好了（%.1f 秒）\n", chrono::duration<double>(chrono::steady_clock::now() - t0).count());

    DevScores rec(dev.data);
    Planner planner(dev.data, dev.transit, rec);
    dev.rec = &rec;
    dev.planner = &planner;

    // 預設：星期三，臺中車站 9:00 出發、18:00 回到臺中車站（找不到就用第一個起點用的地點）
    int station = spotCount;
    for (int id : dev.data.searchByName("臺中車站")) station = id;
    dev.req.startPlace = station;
    dev.req.endPlace = station;
    dev.req.weekday = 3;
    dev.req.startMin = 9 * 60;
    dev.req.endMin = 18 * 60;

    printHelp();
    printSettings(dev);
    string line;
    while (true) {
        cout << "\n> " << flush;
        if (!getline(cin, line)) break;
        vector<string> w = words(line);
        if (w.empty()) continue;
        if (w[0] == "quit" || w[0] == "q" || w[0] == "exit") break;
        handle(dev, w);
    }
    return 0;
}
