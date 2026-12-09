// console 版。
// 這裡只負責讀使用者輸入、把結果印出來，所有計算都交給 TripSession。
// 輸入流程在 input.cpp（改自 A 的輸入程式）。
//
// 畫面是一層一層的選單，每一層都是打編號選：
//   主選單：1 開始排行程、2 依類別看地點、0 離開
//   開始排行程 → 問輸入（input.cpp）→ 排第一輪 → 每一輪的選單：
//     1 重排：刪除、只留、新增、替換、取消刪除、改設定，都先改草稿，選「執行」才真的排（會補新景點）
//     2 微調：拿掉景點、只留這些，馬上套用（不補新景點）
//     3 確認：印完整的行程，寫出網頁檔（web/map.html 打開就看得到地圖），回到主選單
//     4 其他：看完整行程、回到上一輪、看推薦清單、放棄這次行程
// 推薦清單不會每一輪都印，要新增景點（或在「其他」裡）才看得到。

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "input.h"
#include "session/trip_session.h"

using namespace std;

static const char* SHORT_CAT[7] = {"藝文", "美食", "文創", "自然", "購物", "單車", "慢活"};
static const string WEB_FOLDER = "web";       // 網頁檔寫到哪裡（map.html 在這個資料夾）

// 選單之間怎麼跳：每個選單做完，回傳下一步要去哪裡
enum class Step {
    Round,      // 每一輪的選單（重排、微調、確認、其他）
    Edit,       // 重排的選單
    Main,       // 回主選單
    Quit,       // 讀不到輸入了（Ctrl+D），結束程式
};

// 小工具
static bool isNumber(const string& text) {
    if (text.empty()) return false;
    for (char ch : text) {
        if (ch < '0' || ch > '9') return false;
    }
    return true;
}

// 一行切成一個一個字（空白或半形逗號隔開）
static vector<string> words(string line) {
    for (char& ch : line) {
        if (ch == ',') ch = ' ';
    }
    vector<string> w;
    string x;
    stringstream ss(line);
    while (ss >> x) w.push_back(x);
    return w;
}

// 讀一行，讀不到（Ctrl+D）回傳 false
static bool readLine(string& line) {
    if (!getline(cin, line)) return false;
    line = trim(line);
    return true;
}

// 字串印在終端機上佔幾格：英文數字 1 格，中文和全形符號 2 格。
// 什麼時候用：要讓中文名稱後面的欄位對齊的時候（cout 的 setw 是算位元組，中文會歪掉）。
static int displayWidth(const string& text) {
    int width = 0;
    size_t i = 0;
    while (i < text.size()) {
        unsigned char ch = text[i];
        if (ch < 0x80) {                 // 1 個位元組：英文、數字、半形符號
            width += 1;
            i += 1;
        } else if ((ch >> 5) == 0x6) {   // 2 個位元組：拉丁字母之類，1 格
            width += 1;
            i += 2;
        } else if ((ch >> 4) == 0xE) {   // 3 個位元組：中文、全形符號，2 格
            width += 2;
            i += 3;
        } else {                         // 4 個位元組：emoji 之類，2 格
            width += 2;
            i += 4;
        }
    }
    return width;
}

// 在後面補空白，補到 width 格。本來就比較寬的話不動
static string padRight(const string& text, int width) {
    return text + string(max(0, width - displayWidth(text)), ' ');
}

// 置中：前面補空白，讓文字在 width 格裡置中
static string center(const string& text, int width) {
    return string(max(0, (width - displayWidth(text)) / 2), ' ') + text;
}

// 行程裡第 n 個景點（畫面上的編號，從 1 開始）在 stops 的第幾個。沒有回傳 -1
static int spotIndex(const Itinerary& it, int n) {
    int count = 0;
    for (int i = 0; i < (int)it.stops.size(); i++) {
        if (it.stops[i].kind == ItineraryStop::Spot) {
            count++;
            if (count == n) return i;
        }
    }
    return -1;
}

// 「3」是行程裡第 3 個景點；不是數字的話用名字找。找不到回傳 -1
static int toPlace(TripSession& session, const string& token) {
    if (isNumber(token)) {
        int idx = spotIndex(session.itinerary(), stoi(token));
        if (idx < 0) {
            cout << "行程裡沒有第 " << token << " 站。\n";
            return -1;
        }
        return session.itinerary().stops[idx].placeId;
    }
    return findPlace(session.data(), token);
}

// 一個景點有哪些類別，例如「藝文、文創、慢活」
static string categoryText(const Place& p) {
    string cats;
    for (int c = 0; c < 7; c++) {
        if (p.category[c]) cats += (cats.empty() ? "" : "、") + string(SHORT_CAT[c]);
    }
    return cats;
}

// 一個景點一週的開放時間，連續幾天時間一樣的併成一段，
// 例如「週一公休、週二～五 09:00～17:00、週六日 09:00～18:00」
static string hoursText(const Place& p) {
    static const int ORDER[7] = {1, 2, 3, 4, 5, 6, 0};       // 從星期一排到星期日
    static const char* DAY[7] = {"一", "二", "三", "四", "五", "六", "日"};
    auto hoursOf = [&](int k) -> string {                   // ORDER 第 k 天的時間
        int d = ORDER[k];
        if (p.openMin[d] < 0) return "";                      // 公休
        if (p.openMin[d] == 0 && p.closeMin[d] >= 24 * 60) return "24 小時";
        return formatMinutes(p.openMin[d]) + "～" + formatMinutes(p.closeMin[d]);
    };
    string text;
    int i = 0;
    while (i < 7) {
        int j = i;                                           // i～j 這幾天的時間一樣
        while (j + 1 < 7 && hoursOf(j + 1) == hoursOf(i)) j++;
        string days = "週" + string(DAY[i]);
        if (j == i + 1) days += DAY[j];                      // 兩天：週六日
        if (j > i + 1) days += "～" + string(DAY[j]);         // 三天以上：週二～五
        if (i == 0 && j == 6) days = "每天";
        string h = hoursOf(i);
        text += (text.empty() ? "" : "、") + days + (h.empty() ? "公休" : " " + h);
        i = j + 1;
    }
    return text;
}


// 印出來

static string legSummary(const Leg& leg) {
    string text;
    for (const Segment& seg : leg.segments) {
        if (!text.empty()) text += " → ";
        int mins = seg.arriveMin - seg.departMin;
        if (seg.mode == "walk") {
            text += "步行 " + to_string(mins) + " 分";
        } else if (seg.mode == "bike") {
            text += "YouBike " + to_string(mins) + " 分";
        } else {
            text += "公車 " + seg.lineName + "（" + seg.fromName + " → " + seg.toName + "）";
        }
    }
    return text;
}

// 一段交通的每一小段，一行一個（完整版用）
static void printLegFull(const Leg& leg) {
    for (const Segment& seg : leg.segments) {
        cout << "      " << formatMinutes(seg.departMin) << "～" << formatMinutes(seg.arriveMin) << "  ";
        if (seg.mode == "walk") {
            cout << "步行到 " << seg.toName;
        } else if (seg.mode == "bike") {
            cout << "騎 YouBike：" << seg.fromName << " 借 → " << seg.toName << " 還";
        } else {
            cout << "搭 " << seg.lineName << "：" << seg.fromName << " 上車 → " << seg.toName << " 下車";
        }
        cout << "（" << seg.arriveMin - seg.departMin << " 分）\n";
    }
}

// 印行程。full 是 true 的話每段交通印每一小段，不然一段一行。
// title 是標題，沒給的話是「第幾輪的行程」
static void printItinerary(TripSession& session, bool full, const string& title = "") {
    const Itinerary& it = session.itinerary();
    const DataStore& data = session.data();
    if (it.stops.empty()) {
        cout << "（還沒有行程）\n";
        return;
    }
    string head = title.empty() ? "第 " + to_string(session.roundCount()) + " 輪的行程" : title;
    cout << "\n------------------ " << head << " ------------------\n";
    int n = 0;
    for (int i = 0; i < (int)it.stops.size(); i++) {
        const ItineraryStop& st = it.stops[i];
        if (st.kind == ItineraryStop::Start) {
            cout << " 起  " << formatMinutes(st.departMin) << "        從 " << data.place(st.placeId).name << " 出發\n";
        } else if (st.kind == ItineraryStop::End) {
            cout << " 終  " << formatMinutes(st.arriveMin) << "        到達 " << data.place(st.placeId).name << "\n";
        } else if (st.kind == ItineraryStop::Meal) {
            cout << " 食  " << formatMinutes(st.startMin) << "～" << formatMinutes(st.departMin) << "  "
                 << (st.isDinner ? "晚餐" : "午餐") << "（在上一站附近吃，吃什麼自己決定）\n";
        } else {
            n++;
            const Place& p = data.place(st.placeId);
            cout << (n < 10 ? "  " : " ") << n << "  " << formatMinutes(st.startMin) << "～"
                 << formatMinutes(st.departMin) << "  " << p.name;
            if (st.startMin > st.arriveMin) {
                cout << "（" << formatMinutes(st.arriveMin) << " 到，等開門）";
            }
            if (p.ticket > 0) cout << "  門票 " << p.ticket << " 元";
            cout << "\n";
        }
        if (i < (int)it.legs.size() && !it.legs[i].segments.empty()) {   // 到下一站的交通
            const Leg& leg = it.legs[i];
            if (full) {
                printLegFull(leg);
            } else {
                cout << "      ↓ " << leg.arriveMin - leg.departMin << " 分：" << legSummary(leg) << "\n";
            }
        }
    }
    int total = it.fareTotal + it.ticketTotal + it.mealTotal;
    cout << "費用：車資 " << it.fareTotal << " 元＋門票 " << it.ticketTotal << " 元＋餐費（估計）" << it.mealTotal
         << " 元＝" << total << " 元\n";
    for (const string& w : it.warnings) {
        cout << "※ " << w << "\n";
    }
}

// 印推薦清單的第 from～to-1 個，一個一行，名稱後面的欄位對齊
// （欄寬用整份清單算，分頁印的時候每一頁才會對齊）
static void printRecRows(TripSession& session, const vector<int>& recs, int from, int to) {
    int nameWidth = 0;                               // 名稱最寬的，最多 26 格
    for (int id : recs) {
        nameWidth = max(nameWidth, displayWidth(session.data().place(id).name));
    }
    nameWidth = min(nameWidth, 26);
    for (int k = from; k < to; k++) {
        const Place& p = session.data().place(recs[k]);
        ostringstream row;
        row << "  " << setw(2) << k + 1 << ". " << padRight(p.name, nameWidth) << "  " << setw(3)
            << (int)(session.scoreOf(recs[k]) + 0.5) << " 分  評分 " << fixed << setprecision(1) << p.rating
            << "  停留 " << setw(3) << p.stayMin << " 分  " << categoryText(p);
        if (p.ticket > 0) row << "  門票 " << p.ticket << " 元";
        cout << row.str() << "\n";
    }
}

// 列出目前行程裡的景點和編號，讓使用者看著選（刪除、替換、微調用）。
// 重排的草稿裡已經刪掉、還沒執行的，後面會標出來
static void printSpots(TripSession& session) {
    const set<int>& deleted = session.draft().request.dontGo;
    cout << "目前行程裡的景點：\n";
    int n = 0;
    for (const ItineraryStop& st : session.itinerary().stops) {
        if (st.kind != ItineraryStop::Spot) continue;
        n++;
        cout << "  " << n << ". " << session.data().place(st.placeId).name;
        if (deleted.count(st.placeId) > 0) cout << "（已刪除，還沒執行）";
        cout << "\n";
    }
    if (n == 0) cout << "  （還沒有行程，可以打地點名稱）\n";
}

// 印一個選單：標題和選項，最後問「請選擇」
static void printMenu(const string& title, const vector<string>& options) {
    cout << "\n── " << title << " ──\n";
    for (const string& o : options) cout << "  " << o << "\n";
    cout << "請選擇：";
}

// 問「第幾站」，可以打好幾個（用空白隔開），也可以打地點名稱。
// 直接按 Enter 時 ids 是空的。回傳 false 表示讀不到輸入
static bool askStops(TripSession& session, const string& question, vector<int>& ids) {
    cout << question;
    string line;
    if (!readLine(line)) return false;
    ids.clear();
    for (const string& w : words(line)) {
        int id = toPlace(session, w);
        if (id >= 0) ids.push_back(id);
    }
    return true;
}

// 排完一輪


// 一輪排完的結果。排得下就印行程、更新地圖，接著去每一輪的選單；
// 排不下就印衝突和建議，讓使用者套用建議，或回到重排的選單修改
static Step showResult(TripSession& session, PlanResult r) {
    while (!r.ok) {
        cout << "\n排不下：\n";
        for (const Conflict& c : r.conflicts) {
            cout << "  ✗ " << c.message;
            if (!c.places.empty() && c.type == Conflict::OpeningClash) {
                cout << "（";
                for (size_t k = 0; k < c.places.size(); k++) {
                    cout << (k ? "、" : "") << session.data().place(c.places[k]).name;
                }
                cout << "）";
            }
            cout << "\n";
        }
        if (r.suggestions.empty()) {
            cout << "找不到可以直接套用的建議。直接按 Enter 回去修改：";
        } else {
            cout << "建議：\n";
            for (size_t k = 0; k < r.suggestions.size(); k++) {
                cout << "  " << k + 1 << ". " << r.suggestions[k].message << "\n";
            }
            cout << "打編號套用建議，或直接按 Enter 回去修改：";
        }
        string line;
        if (!readLine(line)) return Step::Quit;
        if (isNumber(line) && stoi(line) >= 1 && stoi(line) <= (int)r.suggestions.size()) {
            cout << "排行程中……\n";
            r = session.applySuggestion(r.suggestions[stoi(line) - 1]);
        } else {
            session.backToEdit();
            return Step::Edit;
        }
    }
    printItinerary(session, false);
    session.exportWeb(WEB_FOLDER);                   // 地圖也跟著更新
    return Step::Round;
}

// 重排的選單：每一項都只改草稿，選「執行」才真的排

// 新增：印推薦清單，選了的變成一定要去。回傳 false 表示讀不到輸入
static bool editAdd(TripSession& session) {
    vector<int> recs = session.recommendations();
    if (recs.empty()) {
        cout << "推薦清單是空的，沒有可以新增的景點。\n";
        return true;
    }
    cout << "\n推薦清單（分數高的在前面）：\n";
    int shown = 0;                                   // 已經印了幾個
    string line;
    while (true) {
        int upto = min((int)recs.size(), shown + 10);
        printRecRows(session, recs, shown, upto);
        shown = upto;
        cout << "要加入第幾個（例如 1 3，也可以打名字";
        if (shown < (int)recs.size()) cout << "；打 + 看更多";
        cout << "；直接按 Enter 返回）：";
        if (!readLine(line)) return false;
        if (line != "+") break;
        if (shown >= (int)recs.size()) cout << "沒有更多了。\n";
    }
    if (line.empty()) return true;

    const Settings& s = session.draft().settings;
    vector<int> ids;
    for (const string& w : words(line)) {
        int id = -1;
        if (isNumber(w)) {
            int n = stoi(w);
            if (n >= 1 && n <= (int)recs.size()) id = recs[n - 1];
            else cout << "推薦清單沒有第 " << n << " 個。\n";
        } else {
            id = findPlace(session.data(), w);
        }
        if (id < 0) continue;
        const Place& p = session.data().place(id);
        if (!p.isSpot) {
            cout << p.name << " 不是景點。\n";
        } else if (!session.canVisit(id)) {
            cout << p.name << " 這天去不了（公休或開放時間對不上），不能選。\n";
        } else if (session.draft().request.mustGo.count(id) > 0) {
            cout << p.name << " 已經在行程裡了。\n";
        } else if ((int)(session.justAdded().size() + ids.size()) >= s.maxMustGo) {
            cout << "這一輪已經新增 " << s.maxMustGo << " 個了，" << p.name << " 沒有加入。\n";
        } else {
            ids.push_back(id);
        }
    }
    if (ids.empty()) return true;
    session.add(ids);
    vector<int> added(session.justAdded().begin(), session.justAdded().end());
    int need = session.timeBarMinutes(added);        // D7 時間條：粗估
    int have = session.draft().request.endMin - session.draft().request.startMin;
    cout << "已加入（還沒排）。時間條：大概要 " << formatDuration(need) << "，可用 " << formatDuration(have);
    cout << (need > have ? "（可能排不下）" : "") << "。\n";
    return true;
}

// 替換：選一站，再選就近或任選。回傳 false 表示讀不到輸入
static bool editReplace(TripSession& session) {
    if (session.roundCount() == 0) {
        cout << "還沒有行程，沒有可以替換的。\n";
        return true;
    }
    printSpots(session);
    cout << "要替換第幾站（直接按 Enter 返回）：";
    string line;
    if (!readLine(line)) return false;
    if (line.empty()) return true;
    int idx = isNumber(line) ? spotIndex(session.itinerary(), stoi(line)) : -1;
    if (idx < 0) {
        cout << "行程裡沒有第 " << line << " 站。\n";
        return true;
    }
    string old = session.data().place(session.itinerary().stops[idx].placeId).name;
    cout << "替換「" << old << "」：1 就近（交通 15 分鐘內）  2 任選（直接按 Enter 返回）：";
    if (!readLine(line)) return false;

    vector<int> options;
    if (line == "1") {
        cout << "找附近的景點……\n";
        options = session.replaceOptions(idx);       // D6：換了也排得下的
        if (options.empty()) {
            cout << "附近沒有換了也排得下的景點。\n";
            return true;
        }
    } else if (line == "2") {
        options = session.recommendations();
    } else {
        return true;
    }
    if (options.size() > 15) options.resize(15);
    printRecRows(session, options, 0, (int)options.size());
    cout << "換成第幾個（直接按 Enter 返回）：";
    if (!readLine(line)) return false;
    if (!isNumber(line) || stoi(line) < 1 || stoi(line) > (int)options.size()) {
        cout << "沒有替換。\n";
        return true;
    }
    session.replace(idx, options[stoi(line) - 1]);
    cout << "已替換（還沒排）。\n";
    return true;
}

// 取消刪除。回傳 false 表示讀不到輸入
static bool editRestore(TripSession& session) {
    vector<int> deleted = session.deletedPlaces();
    if (deleted.empty()) {
        cout << "沒有刪除過的景點。\n";
        return true;
    }
    cout << "已刪除的景點：\n";
    for (size_t k = 0; k < deleted.size(); k++) {
        cout << "  " << k + 1 << ". " << session.data().place(deleted[k]).name << "\n";
    }
    cout << "要取消刪除第幾個（可以打好幾個；直接按 Enter 返回）：";
    string line;
    if (!readLine(line)) return false;
    for (const string& x : words(line)) {
        if (isNumber(x) && stoi(x) >= 1 && stoi(x) <= (int)deleted.size()) {
            session.restore(deleted[stoi(x) - 1]);
            cout << session.data().place(deleted[stoi(x) - 1]).name << " 會重新出現在推薦清單。\n";
        }
    }
    return true;
}

static Step editMenu(TripSession& session) {
    while (true) {
        bool hasTrip = session.roundCount() > 0;
        string cancel = hasTrip ? "0. 取消：修改都不要，回到第 " + to_string(session.roundCount()) + " 輪"
                                : "0. 放棄這次行程，回主選單";
        printMenu("重排：先改好，選 7 執行才會重新排", {
            "1. 刪除景點",
            "2. 只留這些景點（其他的刪除）",
            "3. 新增景點（從推薦清單選）",
            "4. 替換景點",
            "5. 取消刪除",
            "6. 改設定（時間、興趣、MBTI、終點、預算、交通、步調、吃飯）",
            "7. 執行：照修改重新排（會補新景點）",
            cancel,
        });
        string line;
        if (!readLine(line)) return Step::Quit;

        if (line == "1" || line == "2") {            // 刪除、只留這些
            printSpots(session);
            vector<int> ids;
            string q = line == "1" ? "要刪除第幾站" : "要留下第幾站";
            if (!askStops(session, q + "（例如 3 5，也可以打名字；直接按 Enter 返回）：", ids)) return Step::Quit;
            if (ids.empty()) continue;
            if (line == "1") session.deletePlaces(ids);
            else session.keepOnly(ids);
            cout << "已改（還沒排）。\n";
        } else if (line == "3") {                    // 新增
            if (!editAdd(session)) return Step::Quit;
        } else if (line == "4") {                    // 替換
            if (!editReplace(session)) return Step::Quit;
        } else if (line == "5") {                    // 取消刪除
            if (!editRestore(session)) return Step::Quit;
        } else if (line == "6") {                    // 改設定
            TripRequest r = session.draft().request;
            Settings st = session.draft().settings;
            if (!editSettings(session.data(), r, st)) return Step::Quit;
            session.changeSettings(r, st);
            cout << "設定改好了（還沒排）。\n";
        } else if (line == "7") {                    // 執行
            cout << "排行程中……\n";
            Step next = showResult(session, session.replan());
            if (next != Step::Edit) return next;     // 排不下又選「回去修改」的話，留在這個選單
        } else if (line == "0") {                    // 取消
            if (!hasTrip) {
                cout << "放棄這次行程。\n";
                return Step::Main;
            }
            session.discardDraft();
            cout << "修改都不要了，回到第 " << session.roundCount() << " 輪。\n";
            printItinerary(session, false);
            return Step::Round;
        } else if (!line.empty()) {
            cout << "沒有這個選項。\n";
        }
    }
}

// 微調的選單：馬上套用，不補新景點
static Step trimMenu(TripSession& session) {
    while (true) {
        printMenu("微調：馬上套用，不補新景點", {
            "1. 拿掉景點",
            "2. 只留這些景點（其他的拿掉）",
            "0. 返回",
        });
        string choice;
        if (!readLine(choice)) return Step::Quit;
        if (choice.empty() || choice == "0") return Step::Round;
        if (choice != "1" && choice != "2") {
            cout << "沒有這個選項。\n";
            continue;
        }

        printSpots(session);
        vector<int> listed;                          // 使用者打的景點
        string q = choice == "1" ? "要拿掉第幾站" : "要留下第幾站";
        if (!askStops(session, q + "（例如 1 2，也可以打名字；直接按 Enter 返回）：", listed)) return Step::Quit;
        if (listed.empty()) continue;

        vector<int> remove;                          // 真的要拿掉的
        int spots = 0;                               // 行程裡有幾個景點
        for (const ItineraryStop& st : session.itinerary().stops) {
            if (st.kind != ItineraryStop::Spot) continue;
            spots++;
            bool isListed = find(listed.begin(), listed.end(), st.placeId) != listed.end();
            if ((choice == "1" && isListed) || (choice == "2" && !isListed)) {   // 拿掉：打的拿掉；只留：沒打的拿掉
                remove.push_back(st.placeId);
            }
        }
        if (remove.empty()) {
            cout << "沒有要拿掉的。\n";
            continue;
        }
        if ((int)remove.size() >= spots) {
            cout << "這樣行程裡就沒有景點了，確定嗎？（y/n）：";
            string line;
            if (!readLine(line)) return Step::Quit;
            if (line != "y" && line != "Y") continue;
        }
        PlanResult r = session.trim(remove);
        if (!r.ok) {
            for (const Conflict& c : r.conflicts) cout << c.message << "\n";
            continue;
        }
        printItinerary(session, false);
        session.exportWeb(WEB_FOLDER);
        return Step::Round;
    }
}

// ===============================================================
// 其他的選單
// ===============================================================
static Step otherMenu(TripSession& session) {
    printMenu("其他", {
        "1. 看完整行程（每一小段交通）",
        "2. 回到上一輪",
        "3. 看推薦清單",
        "4. 放棄這次行程，回主選單",
        "0. 返回",
    });
    string line;
    if (!readLine(line)) return Step::Quit;
    if (line == "1") {
        printItinerary(session, true);
    } else if (line == "2") {
        if (session.undo()) {
            cout << "回到第 " << session.roundCount() << " 輪。\n";
            printItinerary(session, false);
            session.exportWeb(WEB_FOLDER);
        } else {
            cout << "已經是第一輪了。\n";
        }
    } else if (line == "3") {
        vector<int> recs = session.recommendations();
        cout << "\n推薦清單（分數高的在前面；要加入請選「重排」→「新增景點」）：\n";
        printRecRows(session, recs, 0, (int)recs.size());
        if (recs.empty()) cout << "  （沒有了）\n";
    } else if (line == "4") {
        cout << "確定放棄這次行程嗎？不會輸出網頁檔（y/n）：";
        if (!readLine(line)) return Step::Quit;
        if (line == "y" || line == "Y") return Step::Main;
    } else if (!line.empty() && line != "0") {
        cout << "沒有這個選項。\n";
    }
    return Step::Round;
}

// 每一輪的選單
static Step roundMenu(TripSession& session) {
    printMenu("第 " + to_string(session.roundCount()) + " 輪：接下來要做什麼？", {
        "1. 重排：刪除、新增、替換、改設定，再重新排（會補新景點）",
        "2. 微調：拿掉幾站，馬上套用（不補新景點）",
        "3. 確認：印完整行程、寫出網頁檔",
        "4. 其他：看每段交通細節、回到上一輪、看推薦清單……",
    });
    string line;
    if (!readLine(line)) return Step::Quit;
    if (line == "1") return Step::Edit;
    if (line == "2") return trimMenu(session);
    if (line == "4") return otherMenu(session);
    if (line == "3") {
        cout << "\n==================== 完成 ====================";
        printItinerary(session, true, "最後的行程");
        session.exportWeb(WEB_FOLDER);
        cout << "\n網頁檔寫好了：打開 " << WEB_FOLDER << "/map.html 看行程和地圖。祝旅途愉快！\n";
        return Step::Main;
    }
    if (!line.empty()) cout << "沒有這個選項。\n";
    return Step::Round;
}

// ===============================================================
// 主選單的兩個功能
// ===============================================================

// 開始排行程：問輸入、排第一輪，接著在每一輪的選單和重排的選單之間來回，
// 直到確認或放棄。回傳 false 表示讀不到輸入了
static bool planTrip(TripSession& session) {
    // 問使用者：起點、日期、時間必填；MBTI、興趣、終點、預算、交通、一定要去／不想去、微調可以不填
    TripRequest req;
    Settings s;
    if (!askTrip(session.data(), req, s)) return false;
    printTrip(session.data(), req, s);

    cout << "\n排行程中……\n";
    Step step = showResult(session, session.start(req, s));
    while (step == Step::Round || step == Step::Edit) {
        if (step == Step::Round) step = roundMenu(session);
        else step = editMenu(session);
    }
    return step != Step::Quit;
}

// 依類別看地點：選一類，列出這一類的景點（評分高的在前面）。回傳 false 表示讀不到輸入了
static bool browseByCategory(const DataStore& data) {
    while (true) {
        vector<string> options;
        for (int c = 0; c < 7; c++) {
            int count = 0;
            for (const Place& p : data.places()) {
                if (p.isSpot && p.category[c]) count++;
            }
            options.push_back(to_string(c + 1) + ". " + categoryName(c) + "（" + to_string(count) + " 個）");
        }
        options.push_back("0. 返回主選單");
        printMenu("依類別看地點", options);

        string line;
        if (!readLine(line)) return false;
        if (line.empty() || line == "0") return true;
        if (!isNumber(line) || stoi(line) < 1 || stoi(line) > 7) {
            cout << "沒有這個選項。\n";
            continue;
        }
        int c = stoi(line) - 1;

        vector<int> ids;                             // 這一類的景點
        for (const Place& p : data.places()) {
            if (p.isSpot && p.category[c]) ids.push_back(p.id);
        }
        sort(ids.begin(), ids.end(), [&](int a, int b) {   // 評分高的在前面，同分照名稱
            if (data.place(a).rating != data.place(b).rating) return data.place(a).rating > data.place(b).rating;
            return data.place(a).name < data.place(b).name;
        });
        int nameWidth = 0;
        for (int id : ids) nameWidth = max(nameWidth, displayWidth(data.place(id).name));
        nameWidth = min(nameWidth, 26);

        cout << "\n" << categoryName(c) << "：" << ids.size() << " 個（評分高的在前面）\n";
        for (size_t k = 0; k < ids.size(); k++) {
            const Place& p = data.place(ids[k]);
            ostringstream row;
            row << "  " << setw(2) << k + 1 << ". " << padRight(p.name, nameWidth) << "  評分 " << fixed
                << setprecision(1) << p.rating << "  停留 " << setw(3) << p.stayMin << " 分  "
                << (p.ticket > 0 ? "門票 " + to_string(p.ticket) + " 元" : "免費");
            cout << row.str() << "\n      " << hoursText(p) << "\n";
        }
    }
}

// ===============================================================
// main
// ===============================================================
int main() {
    cout << "讀資料、建交通圖中……\n";
    TripSession session;    // 所有模組都在裡面建好了
    if (!session.init("data/csv")) {
        cout << session.initError() << "\n（要在專案根目錄執行，例如 ./build/ttp）\n";
        return 1;
    }
    session.exportWeb(WEB_FOLDER);                   // 推薦前的總覽地圖：只有景點

    const int WIDTH = 50;
    string line;
    while (true) {
        cout << "\n" << string(WIDTH, '=') << "\n"
             << center("台中大眾運輸行程規劃", WIDTH) << "\n"
             << string(WIDTH, '=') << "\n"
             << "  1. 開始排行程\n"
             << "  2. 依類別看地點\n"
             << "  0. 離開\n"
             << "請選擇：";
        if (!readLine(line)) break;
        if (line == "1") {
            if (!planTrip(session)) break;
        } else if (line == "2") {
            if (!browseByCategory(session.data())) break;
        } else if (line == "0") {
            break;
        } else if (!line.empty()) {
            cout << "沒有這個選項。\n";
        }
    }
    cout << "\n再見！\n";
    return 0;
}
