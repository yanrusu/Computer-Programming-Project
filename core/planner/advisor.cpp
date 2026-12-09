#include "planner/advisor.h"

#include <algorithm>   // sort
#include <string>      // to_string
using namespace std;

// 把傳進來的四樣東西記起來，下面的函式都會用到
Advisor::Advisor(const DataStore& data, TravelOracle& travel, const Recommender& rec,
                 Planner& planner)
    : data_(data), travel_(travel), rec_(rec), planner_(planner) {}

// ===============================================================
// 這個檔案自己用的小工具
// ===============================================================

// 分鐘換成給人看的「9:05」
static string clockText(int minutes) {
    string text = to_string(minutes / 60) + ":";     // 幾點
    if (minutes % 60 < 10) {                         // 分鐘只有一位數
        text += "0";                                 // 補 0
    }
    return text + to_string(minutes % 60);           // 接上分鐘
}

// 從 req 拿掉一些一定要去的景點（mustGo 和 keptOrder 都要拿掉）
static void removeMustGo(TripRequest& req, const vector<int>& ids) {
    for (int id : ids) {                             // 每個要拿掉的
        req.mustGo.erase(id);                        // 從一定要去拿掉
        for (int k = 0; k < (int)req.keptOrder.size(); k++) {   // 找它在上一輪順序的位置
            if (req.keptOrder[k] == id) {            // 找到了
                req.keptOrder.erase(req.keptOrder.begin() + k);   // 拿掉
                break;                               // 同一個景點只會出現一次
            }
        }
    }
}

// ===============================================================
// D5：排不下時給建議
// ===============================================================

// 一個景點的名字，訊息用。好幾個的話用「、」接起來
string Advisor::names(const vector<int>& ids) const {
    string text;                                     // 接起來的名字
    for (int i = 0; i < (int)ids.size(); i++) {      // 每個景點
        if (i > 0) {                                 // 不是第一個
            text += "、";                             // 中間加頓號
        }
        text += data_.place(ids[i]).name;            // 加上名字
    }
    return text;                                     // 回傳
}

// 照建議改一份輸入和設定，問 D4 排不排得下
bool Advisor::works(const Suggestion& sug, const TripRequest& req, const Settings& s) {
    TripRequest r = req;                             // 複製一份輸入
    Settings t = s;                                  // 複製一份設定
    if (sug.action == Suggestion::DropNew || sug.action == Suggestion::RemoveExisting) {
        removeMustGo(r, sug.places);                 // 拿掉這些景點
    } else if (sug.action == Suggestion::ExtendEnd) {
        r.endMin = sug.newEndMin;                    // 結束時間延後
    } else if (sug.action == Suggestion::FastPace) {
        t.paceFactor = 0.75;                         // 緊湊步調
    } else if (sug.action == Suggestion::IgnoreBudget) {
        t.ignoreBudget = true;                       // 不管預算
    } else if (sug.action == Suggestion::IgnoreMeal) {
        t.ignoreMeal = true;                         // 不吃飯
    }
    return planner_.mustGoCheck(r, t).ok;            // D4：改完排不排得下
}

vector<Suggestion> Advisor::suggest(const TripRequest& req, const Settings& s,
                                    const vector<Conflict>& conflicts,
                                    const set<int>& justAdded) {
    vector<Suggestion> answer;                       // 驗證過的建議，最多 3 個
    const int maxCount = 3;                          // 最多幾個

    // 先看有哪幾種衝突
    bool timeShort = false, overBudget = false, noMeal = false;
    int shortBy = 0;                                 // 時間差幾分鐘
    for (const Conflict& c : conflicts) {            // 每個衝突
        if (c.type == Conflict::TimeShort) {
            timeShort = true;
            shortBy = c.amount;
        }
        if (c.type == Conflict::OverBudget) overBudget = true;
        if (c.type == Conflict::NoMealTime) noMeal = true;
    }

    // 1. DropNew：不加入這一輪剛新增的
    vector<int> newOnes;                             // 剛新增、而且還在一定要去裡的
    for (int id : justAdded) {
        if (req.mustGo.count(id) > 0) {
            newOnes.push_back(id);
        }
    }
    if (!newOnes.empty()) {                          // 有剛新增的才試
        Suggestion sug;
        sug.action = Suggestion::DropNew;
        sug.places = newOnes;
        sug.message = "不加入剛新增的" + names(newOnes);
        if (works(sug, req, s)) {
            answer.push_back(sug);
        }
    }

    // 2. RemoveExisting：拿掉一個一定要去的，分數低的先試
    vector<int> order(req.mustGo.begin(), req.mustGo.end());   // 所有一定要去的
    sort(order.begin(), order.end(), [&](int a, int b) {       // 分數低的排前面
        return rec_.score(data_.place(a), req, s) < rec_.score(data_.place(b), req, s);
    });
    vector<Suggestion> moreRemoves;                  // 其他也行得通的「拿掉一個」，最後還有空位再放
    for (int id : order) {                           // 每個一定要去的
        if (newOnes.size() == 1 && newOnes[0] == id) {   // 跟 DropNew 一模一樣，不重複給
            continue;
        }
        Suggestion sug;
        sug.action = Suggestion::RemoveExisting;
        sug.places = {id};
        sug.message = "拿掉" + data_.place(id).name;
        if (works(sug, req, s)) {
            if (answer.size() < (size_t)maxCount && moreRemoves.empty()) {
                answer.push_back(sug);               // 第一個行得通的先放
            }
            moreRemoves.push_back(sug);              // 都記下來
            if (moreRemoves.size() >= (size_t)maxCount) {   // 夠多了，不用再試（D4 很花時間）
                break;
            }
        }
    }

    // 3. ExtendEnd：結束時間延後差的那幾分鐘。
    //    延後之後可能多跨一個用餐時段、要多吃一餐，所以不行的話再延一次，最多試 3 次
    if (timeShort && answer.size() < (size_t)maxCount) {
        int newEnd = req.endMin + shortBy;           // 先延後差的分鐘數
        for (int k = 0; k < 3 && newEnd <= 24 * 60; k++) {   // 不超過半夜 12 點
            Suggestion sug;
            sug.action = Suggestion::ExtendEnd;
            sug.newEndMin = newEnd;
            sug.message = "結束時間延後到 " + clockText(newEnd);
            TripRequest r = req;
            r.endMin = newEnd;
            MustGoCheck mc = planner_.mustGoCheck(r, s);   // 延後之後排不排得下
            if (mc.ok) {
                answer.push_back(sug);
                break;
            }
            if (mc.earliestEnd <= newEnd) {          // 不是時間的問題（例如預算），延後也沒用
                break;
            }
            newEnd = mc.earliestEnd;                 // 延到它說的最早結束時間，再試一次
        }
    }

    // 4. FastPace：改成緊湊步調，每站停留短一點
    if ((timeShort || noMeal) && s.paceFactor > 0.75 && answer.size() < (size_t)maxCount) {
        Suggestion sug;
        sug.action = Suggestion::FastPace;
        sug.message = "改成緊湊步調（停留時間 ×0.75）";
        if (works(sug, req, s)) {
            answer.push_back(sug);
        }
    }

    // 5. IgnoreBudget、IgnoreMeal：只有那一種衝突才給
    if (overBudget && !s.ignoreBudget && answer.size() < (size_t)maxCount) {
        Suggestion sug;
        sug.action = Suggestion::IgnoreBudget;
        sug.message = "忽略預算";
        if (works(sug, req, s)) {
            answer.push_back(sug);
        }
    }
    if (noMeal && !s.ignoreMeal && answer.size() < (size_t)maxCount) {
        Suggestion sug;
        sug.action = Suggestion::IgnoreMeal;
        sug.message = "不排吃飯時間";
        if (works(sug, req, s)) {
            answer.push_back(sug);
        }
    }

    // 6. 還有空位：放其他也行得通的「拿掉一個」
    for (int k = 1; k < (int)moreRemoves.size() && answer.size() < (size_t)maxCount; k++) {
        answer.push_back(moreRemoves[k]);
    }
    // 時間不夠、開放時段撞在一起是不能忽略的，所以不會有「忽略時間」這種建議
    return answer;
}

// ===============================================================
// D6：就近替換
// ===============================================================
vector<int> Advisor::nearby(const Itinerary& it, int stopIndex,
                            const TripRequest& req, const Settings& s) {
    vector<int> answer;                              // 可以換的景點
    if (stopIndex < 0 || stopIndex >= (int)it.stops.size()) {   // 沒有這一站
        return answer;
    }
    const ItineraryStop& old = it.stops[stopIndex];  // 要被換掉的那一站
    if (old.kind != ItineraryStop::Spot) {           // 起點、終點、吃飯不能換
        return answer;
    }

    for (int c = 0; c < (int)data_.places().size(); c++) {   // 每個地點
        const Place& p = data_.place(c);
        if (!p.isSpot) continue;                     // 不是景點
        if (req.dontGo.count(c) > 0) continue;       // 被刪掉的
        if (!rec_.canVisit(p, req)) continue;        // 這天去不了
        bool inTrip = false;                         // 已經在行程裡了嗎
        for (const ItineraryStop& st : it.stops) {
            if (st.placeId == c) inTrip = true;
        }
        if (inTrip) continue;

        TravelInfo info = travel_.travel(old.placeId, c, old.arriveMin);   // 從原本那站過去要多久
        if (!info.reachable || info.minutes > s.nearbyMin) continue;     // 不夠近

        vector<ItineraryStop> order = it.stops;      // 複製一份行程
        order[stopIndex].placeId = c;                // 換成 c
        if (planner_.check(order, req, s).ok) {      // D1：換完走得完
            answer.push_back(c);
        }
    }

    // 分數高的在前面
    sort(answer.begin(), answer.end(), [&](int a, int b) {
        return rec_.score(data_.place(a), req, s) > rec_.score(data_.place(b), req, s);
    });
    return answer;
}

// ===============================================================
// D7：時間條
// ===============================================================
int Advisor::timeBar(const Itinerary& it, const vector<int>& selected, const Settings& s) const {
    // 勾一下就要更新，所以不問 Planner（太慢），只用加的
    int total = 0;                                   // 加起來幾分鐘
    if (!it.stops.empty()) {                         // 行程不是空的
        const ItineraryStop& last = it.stops.back(); // 最後一站
        int end = last.departMin;                    // 最後一站的離開時間（終點的話離開 = 到達）
        total = end - it.stops[0].departMin;         // 目前行程的時間
    }
    for (int id : selected) {                        // 每個新勾的景點
        total += (int)(data_.place(id).stayMin * s.paceFactor + 0.5);   // 停留 × 步調
        total += s.timeBarTravelMin;                 // 加固定 20 分鐘交通
    }
    return total;                                    // 只估時間，沒有預算條
}
