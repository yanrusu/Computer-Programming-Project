#include "planner/planner.h"   // 自己的宣告

#include <algorithm>   // max、min
#include <climits>     // INT_MAX：還沒找到答案時，拿來當「無限晚」
#include <ctime>       // clock：ILS 計時用
#include <set>         // set：一定要去的清單
#include <string>      // string、to_string
using namespace std;   // .cpp 裡可以寫，後面就不用一直寫 std::

// 這個檔案的函式互相怎麼叫（由上往下）：
//
//   mustGoCheck（D4）── 呼叫 mealSlots（D2）拿吃飯站
//        │            └ 每試一種順序就呼叫 check（D1）
//        ▼
//   ils（D3）── 一直呼叫 greedy（D3）
//                 └ 每試一個位置就呼叫 check（D1）
//                       └ check 問 travel_.travel：兩站之間要多久

// ===============================================================
// 這個檔案自己用的小工具（前面加 static：只有這個 .cpp 看得到）
// ===============================================================

// 分鐘換成給人看的「9:05」
static string clockText(int minutes) {
    int hour = minutes / 60;                         // 幾點
    int minute = minutes % 60;                       // 幾分
    string text = to_string(hour) + ":";             // 先寫「9:」
    if (minute < 10) {                               // 分鐘只有一位數
        text += "0";                                 // 前面補 0，變成「9:05」而不是「9:5」
    }
    text += to_string(minute);                       // 再接上分鐘
    return text;                                     // 回傳
}

// 做一個新的站：kind 是哪一種站、placeId 是哪個地點（吃飯站是 -1）
static ItineraryStop makeStop(ItineraryStop::Kind kind, int placeId) {
    ItineraryStop stop;                              // 新的一站，時間先都是 0
    stop.kind = kind;                                // 起點、景點、吃飯、終點哪一種
    stop.placeId = placeId;                          // 哪個地點
    return stop;                                     // 回傳
}

// 這個景點是不是已經在順序裡了
static bool inRoute(const vector<ItineraryStop>& route, int placeId) {
    for (int i = 0; i < (int)route.size(); i++) {    // 每一站看一次
        if (route[i].placeId == placeId) {           // 找到同一個地點
            return true;                             // 已經在裡面了
        }
    }
    return false;                                    // 看完都沒有
}

// D1 走不完的時候用：填好原因、到目前為止的時間和花費，回傳
static CheckResult failed(CheckResult result, const string& reason, int now, int cost) {
    result.ok = false;                               // 走不完
    result.reason = reason;                          // 為什麼
    result.endMin = now;                             // 算到哪裡停下來的
    result.cost = cost;                              // 到這裡花了多少
    return result;                                   // 回傳
}

// 把傳進來的三樣東西記在 data_、travel_、rec_，下面的函式都會用到
Planner::Planner(const DataStore& data, TravelOracle& travel, const Recommender& rec)
    : data_(data), travel_(travel), rec_(rec) {}     // 冒號後面是「初始化列表」：參考（&）一定要在這裡設定

double Planner::spotValue(int placeId, const TripRequest& req, const Settings& s) const {
    double score = rec_.score(data_.place(placeId), req, s);   // 推薦分數 0～10
    return score - s.perStopPenalty;                 // 減掉每站扣分（預設 0，等於沒扣）
}

// ===============================================================
// D1：檢查一個順序走不走得完（教學 10 第 7 節）
// ===============================================================
CheckResult Planner::check(const vector<ItineraryStop>& order,
                           const TripRequest& req, const Settings& s) {
    CheckResult result;                              // 要回傳的結果，ok 一開始是 false
    result.timed = order;                            // 複製一份順序，等一下把時間填進去
    if (order.empty()) {                             // 連起點都沒有
        return failed(result, "行程是空的", req.startMin, 0);   // 沒辦法算
    }

    int now = req.startMin;                          // 現在幾點：從出發時間開始
    int here = order[0].placeId;                     // 現在在哪裡：第一站（起點）
    int cost = 0;                                    // 一路花了多少錢
    result.timed[0].arriveMin = now;                 // 起點：到達時間 = 出發時間
    result.timed[0].startMin = now;                  // 開始時間也一樣
    result.timed[0].departMin = now;                 // 離開時間也一樣

    for (int i = 1; i < (int)order.size(); i++) {    // 從第二站開始，一站一站往下算
        ItineraryStop& stop = result.timed[i];       // 這一站（用 & 才改得到 result 裡面的那一份）

        // ■ 吃飯站：在上一站附近吃，不用車程
        if (stop.kind == ItineraryStop::Meal) {      // 這一站是吃飯
            int mealFrom = s.lunchFrom;              // 先當作午餐：時段開始
            int mealTo = s.lunchTo;                  // 時段結束
            string mealName = "午餐";                 // 給人看的名字
            if (stop.isDinner) {                     // 其實是晚餐
                mealFrom = s.dinnerFrom;             // 換成晚餐時段開始
                mealTo = s.dinnerTo;                 // 晚餐時段結束
                mealName = "晚餐";                    // 名字也換掉
            }
            stop.arriveMin = now;                    // 不用移動，到達 = 上一站離開
            stop.startMin = max(now, mealFrom);      // 太早就等到用餐時段開始
            if (stop.startMin > mealTo) {            // 開始吃的時候已經過了用餐時段
                return failed(result, "趕不上" + mealName + "（" + clockText(mealTo) + " 前要開始吃）", now, cost);   // 走不完
            }
            stop.departMin = stop.startMin + s.mealMin + s.mealBuffer;   // 吃 60 分鐘＋緩衝 15 分鐘
            cost += s.lunchCost;                     // 餐費（午餐晚餐都用這個數字）
            now = stop.departMin;                    // 現在時間變成吃完的時間
            continue;                                // here 不變，直接看下一站
        }

        // ■ 景點或終點：先移動過去
        const Place& p = data_.place(stop.placeId);  // 這一站的地點資料
        TravelInfo info = travel_.travel(here, stop.placeId, now);   // 問車程：現在出發要多久
        if (!info.reachable) {                       // 到不了
            return failed(result, "到不了" + p.name, now, cost);   // 走不完
        }
        stop.arriveMin = now + info.minutes;         // 到達 = 現在 + 車程
        cost += info.fare;                           // 加上車資
        here = stop.placeId;                         // 人已經在這裡了

        if (stop.kind != ItineraryStop::Spot) {      // 終點：到了就結束，不用停留
            stop.startMin = stop.arriveMin;          // 開始 = 到達
            stop.departMin = stop.arriveMin;         // 離開 = 到達
            now = stop.arriveMin;                    // 現在時間 = 到達終點的時間
            continue;                                // 看下一站（通常終點就是最後一站了）
        }

        // ■ 景點：看開放時間、停留
        int open = p.openMin[req.weekday];           // 今天幾點開門
        int close = p.closeMin[req.weekday];         // 今天幾點關門
        if (open == -1) {                            // -1 表示今天公休
            return failed(result, p.name + " 今天公休", now, cost);   // 走不完
        }
        stop.startMin = max(stop.arriveMin, open);   // 早到就等開門，等多久都可以
        int stay = (int)(p.stayMin * s.paceFactor + 0.5);   // 停留時間 × 步調，四捨五入
        stop.departMin = stop.startMin + stay;       // 離開 = 開始 + 停留
        if (stop.departMin > close) {                // 待不滿就關門了
            return failed(result, p.name + " " + clockText(close) + " 關門，待不滿", now, cost);   // 走不完
        }
        cost += p.ticket;                            // 加上門票
        now = stop.departMin;                        // 現在時間變成離開這個景點的時間
    }

    result.endMin = now;                             // 結束時間：最後一站的離開時間（終點就是到達時間）
    result.cost = cost;                              // 總共花多少
    if (now > req.endMin) {                          // 比使用者要的結束時間晚
        return failed(result, "超過結束時間（" + clockText(now) + " 才結束，要在 " +   // 走不完：原因的前半句
                              clockText(req.endMin) + " 前）", now, cost);   // 後半句
    }
    if (!s.ignoreBudget && req.budget != -1 && cost > req.budget) {   // 有在管預算，而且超過了
        return failed(result, "超過預算 " + to_string(cost - req.budget) + " 元", now, cost);   // 走不完
    }
    result.ok = true;                                // 每一項都沒問題：走得完
    return result;                                   // 回傳
}

// ===============================================================
// D2：這趟要吃哪幾餐（教學 10 第 8 節）
// ===============================================================
vector<ItineraryStop> Planner::mealSlots(const TripRequest& req, const Settings& s) const {
    vector<ItineraryStop> meals;                     // 要吃的每一餐，一餐一站
    if (s.ignoreMeal) {                              // 使用者選了不吃飯
        return meals;                                // 回傳空的
    }

    // 兩段時間 [a1, a2] 和 [b1, b2] 重疊幾分鐘 = min(a2, b2) - max(a1, b1)，小於 0 就是沒重疊
    int lunchOverlap = min(req.endMin, s.lunchTo) - max(req.startMin, s.lunchFrom);      // 跟午餐重疊多久
    int dinnerOverlap = min(req.endMin, s.dinnerTo) - max(req.startMin, s.dinnerFrom);   // 跟晚餐重疊多久

    if (lunchOverlap >= 60) {                        // 跟午餐重疊至少 60 分鐘才吃
        ItineraryStop lunch = makeStop(ItineraryStop::Meal, -1);   // 吃飯站，不排餐廳所以地點是 -1
        lunch.isDinner = false;                      // 午餐
        meals.push_back(lunch);                      // 放進去
    }
    if (dinnerOverlap >= 60) {                       // 晚餐一樣
        ItineraryStop dinner = makeStop(ItineraryStop::Meal, -1);  // 吃飯站
        dinner.isDinner = true;                      // 晚餐
        meals.push_back(dinner);                     // 放進去（午餐在前、晚餐在後）
    }
    return meals;                                    // 回傳
}

// ===============================================================
// D3：貪婪插入（教學 10 第 10 節）
// ===============================================================
Itinerary Planner::greedy(const vector<ItineraryStop>& mustGoOrder,
                          const vector<int>& candidates,
                          const TripRequest& req, const Settings& s) {
    vector<ItineraryStop> route = mustGoOrder;       // 目前的順序，一開始是 D4 給的骨架
    CheckResult current = check(route, req, s);      // 先算一次，知道目前幾點結束

    while (true) {                                   // 一輪插一個，插到塞不下為止
        double bestRatio = -1;                       // 這一輪找到最好的比例，-1 表示還沒找到
        int bestCandidate = -1;                      // 最好的是哪個景點
        int bestPos = -1;                            // 插在第幾個位置

        int lastPos = (int)route.size();             // 最後一個可以插的位置：預設可以插在最後面
        if (!route.empty() && route.back().kind == ItineraryStop::End) {   // 最後一站是終點
            lastPos = (int)route.size() - 1;         // 那就只能插在終點前面
        }

        for (int k = 0; k < (int)candidates.size(); k++) {   // 每個候選景點
            int c = candidates[k];                   // 這個候選的編號
            if (inRoute(route, c)) {                 // 已經在行程裡了
                continue;                            // 跳過
            }
            double value = spotValue(c, req, s);     // 它值幾分
            if (value <= 0) {                        // 扣完沒有分數，加進去沒好處
                continue;                            // 跳過
            }
            for (int pos = 1; pos <= lastPos; pos++) {   // 每個可以插的位置（起點後面才能插）
                vector<ItineraryStop> tryRoute = route;  // 複製一份來試
                tryRoute.insert(tryRoute.begin() + pos, makeStop(ItineraryStop::Spot, c));   // 插在第 pos 個位置
                CheckResult r = check(tryRoute, req, s); // 問 D1 走不走得完
                if (!r.ok) {                         // 走不完
                    continue;                        // 這個位置不行，試下一個
                }
                int extra = r.endMin - current.endMin;   // 多花了多少時間
                if (extra < 1) {                     // 剛好塞進等開門的空檔，可能多花 0 分鐘
                    extra = 1;                       // 當作 1，不能除以 0
                }
                double ratio = value * value / extra;    // 分數² ÷ 多花的時間
                if (ratio > bestRatio) {             // 比目前最好的還好
                    bestRatio = ratio;               // 記下比例
                    bestCandidate = c;               // 記下是哪個景點
                    bestPos = pos;                   // 記下插在哪
                }
            }
        }

        if (bestCandidate == -1) {                   // 這一輪什麼都插不進去
            break;                                   // 結束
        }
        route.insert(route.begin() + bestPos, makeStop(ItineraryStop::Spot, bestCandidate));   // 真的插進去
        current = check(route, req, s);              // 重算一次，更新結束時間
    }

    Itinerary it;                                    // 要回傳的行程
    it.stops = current.timed;                        // 每一站（已經算好時間）
    it.totalScore = 0;                               // 總分從 0 開始加
    for (int i = 0; i < (int)it.stops.size(); i++) { // 每一站
        if (it.stops[i].kind == ItineraryStop::Spot) {   // 只有景點有分數
            it.totalScore += spotValue(it.stops[i].placeId, req, s);   // 加上它的分數
        }
    }
    return it;                                       // 交通細節和費用之後由 TripSession 補
}

// ===============================================================
// D3：ILS，讓貪婪有機會回頭改（教學 10 第 11 節）。不用亂數。
// ===============================================================
Itinerary Planner::ils(const vector<ItineraryStop>& mustGoOrder,
                       const vector<int>& candidates,
                       const TripRequest& req, const Settings& s) {
    clock_t startClock = clock();                    // 記下開始的時間，用來算跑了幾秒
    Itinerary current = greedy(mustGoOrder, candidates, req, s);   // 先貪婪一次
    Itinerary best = current;                        // 目前最好的
    int R = 1;                                       // 從第幾站開始拿掉
    int S = 1;                                       // 一次拿掉幾站
    int noImprove = 0;                               // 連續幾次沒進步

    while (noImprove < s.ilsNoImprove) {             // 連續太多次沒進步就停
        double seconds = (double)(clock() - startClock) / CLOCKS_PER_SEC;   // 已經跑了幾秒
        if (seconds > s.ilsMaxSec) {                 // 跑太久了
            break;                                   // 停
        }

        vector<ItineraryStop> route = current.stops; // 目前的順序
        bool hasEnd = !route.empty() && route.back().kind == ItineraryStop::End;   // 最後一站是不是終點
        int lastInner = (int)route.size() - 1;       // 最後一個可以拿掉的位置（不算起點）
        if (hasEnd) {                                // 有終點的話
            lastInner = (int)route.size() - 2;       // 終點也不能拿
        }
        if (lastInner <= 0) {                        // 起點和終點中間一站都沒有
            break;                                   // 沒東西可以拿，停
        }
        if (R > lastInner) {                         // 開始位置超過了
            R = 1;                                   // 從頭再來
        }
        if (S > lastInner) {                         // 拿太多了
            S = 1;                                   // 回到一次拿一站
        }

        // 搖一下：拿掉第 R 站開始的連續 S 站。起點、終點、一定要去的、吃飯站都不拿
        vector<ItineraryStop> shaken;                // 拿掉之後剩下的
        for (int i = 0; i < (int)route.size(); i++) {    // 每一站
            bool inShake = (i >= R && i < R + S && i <= lastInner);   // 在要拿掉的範圍裡
            bool canRemove = (route[i].kind == ItineraryStop::Spot &&   // 是景點（不是起點、終點、吃飯站）
                              req.mustGo.count(route[i].placeId) == 0);   // 是普通景點（不是一定要去的）
            if (inShake && canRemove) {              // 要拿掉
                continue;                            // 不放進 shaken
            }
            shaken.push_back(route[i]);              // 留下來
        }

        current = greedy(shaken, candidates, req, s);    // 用貪婪補回去
        if (current.totalScore > best.totalScore + 1e-9) {   // 比目前最好的還好（小數比大小留一點誤差）
            best = current;                          // 記下來
            S = 1;                                   // 回到一次拿一站
            noImprove = 0;                           // 沒進步的次數歸零
        } else {                                     // 沒有比較好
            noImprove++;                             // 沒進步的次數 + 1
        }
        R += S;                                      // 下次從後面一點開始拿
        S++;                                         // 下次多拿一站
    }
    return best;                                     // 回傳找到最好的
}

// ===============================================================
// D4：一定要去的排不排得下（教學 10 第 12 節）
// ===============================================================

// 遞迴：order 是已經排好的前幾站，這一層決定「下一站放誰」
void Planner::tryOrders(vector<ItineraryStop>& order, int nextKept, int usedCount,
                        vector<bool>& used,
                        const vector<ItineraryStop>& keptStops,
                        const vector<ItineraryStop>& freeStops,
                        const TripRequest& looseReq, const Settings& looseS) {
    bool keptDone = (nextKept == (int)keptStops.size());     // 留下的景點都放完了
    bool freeDone = (usedCount == (int)freeStops.size());    // 其他的站都放完了

    if (keptDone && freeDone) {                      // 全部放完：這是一種完整的順序
        vector<ItineraryStop> full = order;          // 複製一份
        if (looseReq.endPlace != -1) {               // 有終點的話
            full.push_back(makeStop(ItineraryStop::End, looseReq.endPlace));   // 最後接上終點
        }
        CheckResult r = check(full, looseReq, looseS);   // 算這個順序幾點結束
        if (r.ok && r.endMin < bestEnd_) {           // 走得完，而且比目前最好的還早結束
            bestEnd_ = r.endMin;                     // 記下結束時間
            bestOrder_ = r.timed;                    // 記下順序（算好時間的）
            bestCost_ = r.cost;                      // 記下花費
        }
        return;                                      // 這一支走完了，回上一層
    }

    // 選擇一：放「留下的景點」的下一個（只能照上一輪的順序拿）
    if (!keptDone) {                                 // 還有留下的景點沒放
        order.push_back(keptStops[nextKept]);        // 放進去
        CheckResult r = check(order, looseReq, looseS);  // 排到這裡還行嗎
        if (r.ok && r.endMin < bestEnd_) {           // 剪枝：這站已經不行，或已經不比最好的早，就不用往下
            tryOrders(order, nextKept + 1, usedCount, used, keptStops, freeStops, looseReq, looseS);   // 往下一層
        }
        order.pop_back();                            // 回溯：拿出來，試別的
    }

    // 選擇二：放任何一個還沒用過的站（新指定的景點、吃飯站）
    for (int i = 0; i < (int)freeStops.size(); i++) {    // 每一個可以自由放的站
        if (used[i]) {                               // 已經放過了
            continue;                                // 跳過
        }
        order.push_back(freeStops[i]);               // 放進去
        used[i] = true;                              // 標記用過
        CheckResult r = check(order, looseReq, looseS);  // 排到這裡還行嗎
        if (r.ok && r.endMin < bestEnd_) {           // 剪枝，同上
            tryOrders(order, nextKept, usedCount + 1, used, keptStops, freeStops, looseReq, looseS);   // 往下一層
        }
        used[i] = false;                             // 回溯：取消標記
        order.pop_back();                            // 拿出來，試下一個
    }
}

bool Planner::findEarliest(const TripRequest& req, const Settings& s) {
    TripRequest looseReq = req;                      // 複製一份輸入
    looseReq.endMin = 1440;                          // 先不管結束時間（當作 24:00），才算得出「最早幾點結束」
    Settings looseS = s;                             // 複製一份設定
    looseS.ignoreBudget = true;                      // 先不管預算

    vector<ItineraryStop> keptStops;                 // 要照上一輪順序放的景點
    vector<ItineraryStop> freeStops;                 // 可以放任何位置的站
    set<int> isKept;                                 // 哪些景點放進 keptStops 了

    if ((int)req.mustGo.size() > s.maxMustGo) {      // 一定要去的太多：上一輪留下的照原順序不動
        for (int k = 0; k < (int)req.keptOrder.size(); k++) {   // 上一輪的順序
            int id = req.keptOrder[k];               // 這個景點
            if (req.mustGo.count(id) > 0) {          // 這一輪還是一定要去（沒被刪掉）
                keptStops.push_back(makeStop(ItineraryStop::Spot, id));   // 照順序放
                isKept.insert(id);                   // 記下來
            }
        }
    }
    for (int id : req.mustGo) {                      // 每個一定要去的景點
        if (isKept.count(id) == 0) {                 // 不在 keptStops 裡的
            freeStops.push_back(makeStop(ItineraryStop::Spot, id));   // 都可以自由放
        }
    }
    vector<ItineraryStop> meals = mealSlots(req, s); // 要吃哪幾餐
    for (int k = 0; k < (int)meals.size(); k++) {    // 吃飯站
        freeStops.push_back(meals[k]);               // 也可以自由放
    }

    bestOrder_.clear();                              // 還沒找到任何順序
    bestEnd_ = INT_MAX;                              // 最早結束先當作無限晚
    bestCost_ = 0;                                   // 花費先歸零

    vector<ItineraryStop> order;                     // 正在排的順序
    order.push_back(makeStop(ItineraryStop::Start, req.startPlace));   // 第一站一定是起點
    vector<bool> used(freeStops.size(), false);      // 每個自由的站都還沒用過
    tryOrders(order, 0, 0, used, keptStops, freeStops, looseReq, looseS);   // 開始窮舉

    return !bestOrder_.empty();                      // 有找到就是 true
}

MustGoCheck Planner::mustGoCheck(const TripRequest& req, const Settings& s) {
    MustGoCheck result;                              // 要回傳的結果，ok 一開始是 false

    if (!findEarliest(req, s)) {                     // 一種順序都排不出來
        Settings noMeal = s;                         // 試試看不吃飯
        noMeal.ignoreMeal = true;                    // 不放吃飯站
        Conflict c;                                  // 要回報的衝突
        if (findEarliest(req, noMeal)) {             // 不吃飯就排得下：是吃飯時間被擠掉了
            c.type = Conflict::NoMealTime;           // 沒時間吃飯
            c.message = "排了一定要去的景點，就沒時間吃飯";   // 給使用者看的一句話
        } else {                                     // 不吃飯也排不下：開放時間撞在一起
            c.type = Conflict::OpeningClash;         // 開放時段衝突
            for (int id : req.mustGo) {              // 一次拿掉一個再試，找出是誰造成的
                TripRequest fewer = req;             // 複製一份輸入
                fewer.mustGo.erase(id);              // 拿掉這個景點
                fewer.keptOrder.clear();             // 留下的順序也要拿掉它，重做一份
                for (int k = 0; k < (int)req.keptOrder.size(); k++) {   // 原本的順序
                    if (req.keptOrder[k] != id) {    // 不是被拿掉的那個
                        fewer.keptOrder.push_back(req.keptOrder[k]);   // 留著
                    }
                }
                if (findEarliest(fewer, s)) {        // 拿掉它就排得下了
                    c.places.push_back(id);          // 它是原因之一
                }
            }
            c.message = "這些景點的開放時間排不進同一天";     // 給使用者看的一句話
        }
        result.conflicts.push_back(c);               // 加進衝突清單
        return result;                               // ok 還是 false
    }

    result.bestOrder = bestOrder_;                   // 最早結束的順序
    result.earliestEnd = bestEnd_;                   // 最早幾點能結束
    result.minCost = bestCost_;                      // 那個順序要花多少（目前用這個當最少花費）

    if (bestEnd_ > req.endMin) {                     // 最早也比結束時間晚：時間不夠
        Conflict c;                                  // 要回報的衝突
        c.type = Conflict::TimeShort;                // 時間不夠
        c.amount = bestEnd_ - req.endMin;            // 差幾分鐘
        for (int id : req.mustGo) {                  // 跟每個一定要去的景點都有關
            c.places.push_back(id);                  // 放進去
        }
        c.message = "最早 " + clockText(bestEnd_) + " 才能結束，還差 " + to_string(c.amount) + " 分鐘";   // 給使用者看的一句話
        result.conflicts.push_back(c);               // 加進衝突清單
    }
    if (!s.ignoreBudget && req.budget != -1 && bestCost_ > req.budget) {   // 有在管預算，而且超過
        Conflict c;                                  // 要回報的衝突
        c.type = Conflict::OverBudget;               // 超過預算
        c.amount = bestCost_ - req.budget;           // 超過幾元
        c.message = "超過預算 " + to_string(c.amount) + " 元";   // 給使用者看的一句話
        result.conflicts.push_back(c);               // 加進衝突清單
    }

    result.ok = result.conflicts.empty();            // 沒有任何衝突才算排得下
    return result;                                   // 回傳
}
