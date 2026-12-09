#include "session/trip_session.h"

#include <algorithm>   // max、min、find
#include <string>      // to_string
using namespace std;

// 誰呼叫誰（教學 10 第 0-2 節）：
//
// 畫面 → TripSession.start / replan
//   ├ planner_.mustGoCheck（D4） 一定要去的排得下嗎？
//   ├ 排不下 → advisor_.suggest（D5），這一輪到這裡結束
//   ├ rec_.recommend             推薦清單，前 30 名當候選
//   ├ planner_.ils（D3）         在那個順序中間補景點
//   └ finish                     用 travel_.travelDetail 補交通細節、精確重算時間、cost_.fillCosts 算錢
// （Planner 裡面怎麼互相呼叫，看 planner.cpp 最上面）
//
// history_ 是一疊 RoundState，每一輪存一份完整的，
// 所以回到上一輪不用反著做，直接把最上面那份丟掉就好。
//
// 草稿 draft_：重排模式裡的修改（刪除、新增、改設定……）都先改在這裡，按「執行」（replan）才真的排。
// 不在重排模式時，draft_ 就是現在這一輪的複本。

// ===============================================================
// 這個檔案自己用的小工具
// ===============================================================

// 分鐘換成給人看的「9:05」
static string clockText(int minutes) {
    string text = to_string(minutes / 60) + ":";
    if (minutes % 60 < 10) {
        text += "0";
    }
    return text + to_string(minutes % 60);
}

// 從 vector 裡拿掉某個值（找不到就不動）
static void eraseValue(vector<int>& list, int value) {
    for (int i = 0; i < (int)list.size(); i++) {
        if (list[i] == value) {
            list.erase(list.begin() + i);
            return;
        }
    }
}

// ===============================================================
// 建立、讀資料
// ===============================================================

// 建構函式：照 .h 裡宣告的順序，把每個模組需要的東西交給它
TripSession::TripSession()
    : travel_(transit_),        // 排行程用真的交通
      rec_(data_),
      planner_(data_, travel_, rec_),
      advisor_(data_, travel_, rec_, planner_) {}

// ===============================================================
// 開始
PlanResult TripSession::start(const TripRequest& req, const Settings& s) {
    history_.clear();                                // 換日期就是重新開始
    justAdded_ = req.mustGo;                         // 第一輪填的一定要去，都算「這一輪剛新增的」
    transit_.setDay(req.weekday, req.isHoliday);     // 平日還是假日班表
    transit_.setOptions(req, s);                     // 可以搭哪些交通
    draft_.request = req;                            // 草稿就是這次的輸入
    draft_.request.keptOrder.clear();                // 第一輪沒有上一輪的順序
    draft_.settings = s;
    draft_.itinerary = Itinerary();
    hasDraft_ = true;
    return replan();                                 // 剩下的跟按「執行」一樣
}

// ===============================================================
// 重排模式：只改草稿
// ===============================================================
void TripSession::deletePlaces(const vector<int>& ids) {
    for (int id : ids) {                             // 每個要刪的景點
        draft_.request.mustGo.erase(id);             // 1. 不再是一定要去
        draft_.request.dontGo.insert(id);            // 2. 放進不想去，之後不會再被推薦
        eraseValue(draft_.request.keptOrder, id);    // 3. 從上一輪的順序拿掉
        justAdded_.erase(id);                        // 4. 也不是剛新增的了
    }
    hasDraft_ = true;
}

void TripSession::keepOnly(const vector<int>& ids) {
    vector<int> remove;                              // 要刪掉的
    const Itinerary& it = itinerary();               // 目前這一輪的行程
    for (const ItineraryStop& stop : it.stops) {     // 每一站
        if (stop.kind != ItineraryStop::Spot) {      // 只看景點
            continue;
        }
        if (find(ids.begin(), ids.end(), stop.placeId) == ids.end()) {   // 不在要留的裡面
            remove.push_back(stop.placeId);          // 刪掉
        }
    }
    deletePlaces(remove);
}

void TripSession::add(const vector<int>& ids) {
    // 每一輪新指定的最多 maxMustGo（8）個，畫面上超過就不讓勾，這裡不再檢查
    for (int id : ids) {
        draft_.request.mustGo.insert(id);            // 變成一定要去
        draft_.request.dontGo.erase(id);             // 之前刪過的話，取消刪除
        justAdded_.insert(id);                       // D5 給建議時要知道哪些是剛加的
    }
    hasDraft_ = true;
}

void TripSession::replace(int stopIndex, int newPlaceId) {
    const Itinerary& it = itinerary();
    if (stopIndex < 0 || stopIndex >= (int)it.stops.size() ||
        it.stops[stopIndex].kind != ItineraryStop::Spot) {   // 不是景點站，不能換
        return;
    }
    int oldId = it.stops[stopIndex].placeId;         // 被換掉的景點

    // 新的放在舊的位置：先記下舊的在上一輪順序的第幾個
    vector<int>& kept = draft_.request.keptOrder;
    int pos = (int)(find(kept.begin(), kept.end(), oldId) - kept.begin());

    deletePlaces({oldId});                           // 1. 舊的當作刪除
    add({newPlaceId});                               // 2. 新的變成一定要去
    eraseValue(kept, newPlaceId);                    // 3. 放進上一輪順序裡舊的位置
    if (pos > (int)kept.size()) {
        pos = (int)kept.size();
    }
    kept.insert(kept.begin() + pos, newPlaceId);
    // 一定要去的不超過 8 個時，D4 會自己試所有順序，新的不一定留在原位置；
    // 超過 8 個時，D4 照 keptOrder 排，新的就會在舊的位置
}

void TripSession::restore(int placeId) {
    draft_.request.dontGo.erase(placeId);            // 它就會重新出現在推薦清單
    hasDraft_ = true;
}

void TripSession::changeSettings(const TripRequest& req, const Settings& s) {
    draft_.settings = s;                             // 設定整個換掉
    TripRequest& d = draft_.request;
    d.startMin = req.startMin;                       // 出發、結束時間
    d.endMin = req.endMin;
    d.interest = req.interest;                       // 興趣
    d.mbti = req.mbti;                               // MBTI
    d.budget = req.budget;                           // 預算
    d.allowBus = req.allowBus;                       // 可以搭的交通
    d.allowBike = req.allowBike;
    d.endPlace = req.endPlace;                       // 終點
    // 日期（weekday、isHoliday）和起點不能改，要換就重新 start
    transit_.setOptions(d, s);                       // 交通方式或轉乘緩衝可能改了（會清掉記住的車程）
    hasDraft_ = true;
}

// ===============================================================
// 按「執行」
// ===============================================================
PlanResult TripSession::replan() {
    PlanResult result;
    const TripRequest& req = draft_.request;
    const Settings& s = draft_.settings;

    // 1. D4：一定要去的排得下嗎？
    MustGoCheck mc = planner_.mustGoCheck(req, s);
    if (!mc.ok) {                                    // 2. 排不下：給建議，草稿留著
        result.ok = false;
        result.conflicts = mc.conflicts;
        result.suggestions = advisor_.suggest(req, s, mc.conflicts, justAdded_);
        hasDraft_ = true;                            // 還在重排模式，可以「返回修改」或套用建議
        return result;
    }

    // 3. 排得下：推薦前 30 名當候選，ILS 在 D4 的順序中間補景點
    vector<int> candidates = rec_.recommend(req, s);
    if ((int)candidates.size() > s.candidateCount) {
        candidates.resize(s.candidateCount);
    }
    Itinerary it = planner_.ils(mc.bestOrder, candidates, req, s);
    // （如果之後決定砍掉 ILS，上面改成 planner_.greedy 就好）

    // 4、5. 交通細節、精確時間、費用、提醒
    finish(it, req, s);

    // 6、7. 存成新的一輪
    saveRound(it);
    result.ok = true;
    result.itinerary = it;
    return result;
}

void TripSession::discardDraft() {
    if (history_.empty()) {                          // 第一輪就排不下，沒有可以回去的
        return;
    }
    draft_ = history_.back();                        // 回到現在這一輪
    justAdded_.clear();
    hasDraft_ = false;
    transit_.setOptions(draft_.request, draft_.settings);   // 交通方式可能被草稿改過，改回來
}

// ===============================================================
// 微調：拿掉幾站，馬上套用
// ===============================================================
PlanResult TripSession::trim(const vector<int>& removeIds) {
    PlanResult result;
    if (history_.empty()) {                          // 還沒有行程
        return result;
    }
    RoundState next = history_.back();               // 從現在這一輪改（重排模式沒執行的修改不算）
    transit_.setOptions(next.request, next.settings);   // 交通方式用這一輪的

    // 1、2. 拿掉 removeIds 裡的景點，剩下的照原順序
    vector<ItineraryStop> order;
    for (const ItineraryStop& stop : next.itinerary.stops) {
        bool removed = stop.kind == ItineraryStop::Spot &&
                       find(removeIds.begin(), removeIds.end(), stop.placeId) != removeIds.end();
        if (!removed) {
            order.push_back(stop);
        } else {
            next.itinerary.totalScore -=             // 分數也扣掉（跟 Planner 一樣減每站扣分）
                rec_.score(data_.place(stop.placeId), next.request, next.settings) -
                next.settings.perStopPenalty;
        }
    }

    // 3. 被拿掉的變成不想去
    for (int id : removeIds) {
        next.request.mustGo.erase(id);
        next.request.dontGo.insert(id);
        eraseValue(next.request.keptOrder, id);
    }

    // 4. D1 重算時間。少一站只會讓後面提早到，所以照理一定走得完
    CheckResult r = planner_.check(order, next.request, next.settings);
    if (!r.ok) {                                     // 保險：真的走不完就不套用
        Conflict c;
        c.message = "拿掉之後反而排不下：" + r.reason;
        result.conflicts.push_back(c);
        return result;
    }
    next.itinerary.stops = r.timed;

    // 5. 交通細節和費用。6. 全部刪光也照樣存，畫面會提示「行程裡沒有景點」
    finish(next.itinerary, next.request, next.settings);

    // 7. 存成新的一輪
    history_.push_back(next);
    draft_ = next;
    justAdded_.clear();
    hasDraft_ = false;
    result.ok = true;
    result.itinerary = next.itinerary;
    return result;
}

// ===============================================================
// 排不下的時候
// ===============================================================
PlanResult TripSession::applySuggestion(const Suggestion& sug) {
    if (sug.action == Suggestion::DropNew || sug.action == Suggestion::RemoveExisting) {
        deletePlaces(sug.places);                    // 拿掉這些景點
    } else if (sug.action == Suggestion::ExtendEnd) {
        draft_.request.endMin = sug.newEndMin;       // 延後結束
    } else if (sug.action == Suggestion::FastPace) {
        draft_.settings.paceFactor = 0.75;           // 緊湊步調
    } else if (sug.action == Suggestion::IgnoreBudget) {
        draft_.settings.ignoreBudget = true;         // 忽略預算
    } else if (sug.action == Suggestion::IgnoreMeal) {
        draft_.settings.ignoreMeal = true;           // 不吃飯
    }
    return replan();                                 // 改完再排一次
}

void TripSession::backToEdit() {
    hasDraft_ = true;                                // 草稿本來就還在，回到重排模式就好
}

// ===============================================================
// 回到上一輪
// ===============================================================
bool TripSession::undo() {
    if (history_.size() <= 1) {                      // 只剩第一輪，或還沒開始
        return false;
    }
    history_.pop_back();                             // 丟掉最上面那一輪
    draft_ = history_.back();                        // 草稿變回上一輪
    justAdded_.clear();
    hasDraft_ = false;
    transit_.setOptions(draft_.request, draft_.settings);   // 那一輪的交通方式
    return true;
}

// ===============================================================
// 給畫面顯示的資料
// ===============================================================
const DataStore& TripSession::data() const {
    return data_;
}

const RoundState& TripSession::draft() const {
    return draft_;
}

bool TripSession::inDraft() const {
    return hasDraft_;
}

const set<int>& TripSession::justAdded() const {
    return justAdded_;
}

bool TripSession::canVisit(int placeId) const {
    return rec_.canVisit(data_.place(placeId), draft_.request);
}

double TripSession::scoreOf(int placeId) const {
    return rec_.score(data_.place(placeId), draft_.request, draft_.settings);
}

int TripSession::roundCount() const {
    return (int)history_.size();
}

const Itinerary& TripSession::itinerary() const {
    // 還沒開始排就回傳空的行程，不然回傳最上面那一輪的
    if (history_.empty()) {
        return empty_;
    }
    return history_.back().itinerary;
}

vector<int> TripSession::recommendations() const {
    // 不在重排模式時，草稿就是現在這一輪，所以一樣用草稿
    return rec_.recommend(draft_.request, draft_.settings);
}

vector<int> TripSession::deletedPlaces() const {
    vector<int> answer(draft_.request.dontGo.begin(), draft_.request.dontGo.end());
    return answer;
}

vector<int> TripSession::replaceOptions(int stopIndex) {
    return advisor_.nearby(itinerary(), stopIndex, draft_.request, draft_.settings);
}

int TripSession::timeBarMinutes(const vector<int>& selected) const {
    return advisor_.timeBar(itinerary(), selected, draft_.settings);
}

// ===============================================================
// 輸出
// ===============================================================
void TripSession::exportWeb(const string& folder) const {
    web_.writePlaces(data_, folder);                 // 所有地點（總覽地圖）
    web_.writeTrip(itinerary(), data_, folder);      // 目前的行程（還沒排就是空的）
    web_.writeRoutes(csvDir_, folder);               // 公車路線（已經有就不重寫）
}

// ===============================================================
// 只有這個檔案用的：排完之後的收尾
// ===============================================================

// 用 travelDetail 照精確的出發時間，一站一站重算時間（規則跟 D1 check 一樣），順便填 it.legs
string TripSession::retime(Itinerary& it, const TripRequest& req, const Settings& s) {
    it.legs.clear();
    if (it.stops.empty()) {
        return "";
    }
    int now = req.startMin;                          // 現在幾點
    int here = it.stops[0].placeId;                  // 現在在哪裡（起點）
    it.stops[0].arriveMin = now;
    it.stops[0].startMin = now;
    it.stops[0].departMin = now;

    for (int i = 1; i < (int)it.stops.size(); i++) {
        ItineraryStop& stop = it.stops[i];

        if (stop.kind == ItineraryStop::Meal) {      // 吃飯：在上一站附近吃，交通是 0 分鐘的空 Leg
            Leg none;
            none.departMin = now;
            none.arriveMin = now;
            it.legs.push_back(none);
            int from = stop.isDinner ? s.dinnerFrom : s.lunchFrom;
            int to = stop.isDinner ? s.dinnerTo : s.lunchTo;
            stop.arriveMin = now;
            stop.startMin = max(now, from);          // 太早就等到用餐時段
            stop.departMin = stop.startMin + s.mealMin + s.mealBuffer;
            now = stop.departMin;
            if (stop.startMin > to) {
                return string("趕不上") + (stop.isDinner ? "晚餐" : "午餐");
            }
            continue;                                // here 不變：下一段從上一站出發
        }

        Leg leg = travel_.travelDetail(here, stop.placeId, now);   // 精確的交通
        it.legs.push_back(leg);
        const Place& p = data_.place(stop.placeId);
        if (leg.arriveMin < 0) {                     // 到不了（照理不會發生）
            return "到不了" + p.name;
        }
        stop.arriveMin = leg.arriveMin;
        here = stop.placeId;

        if (stop.kind != ItineraryStop::Spot) {      // 終點
            stop.startMin = stop.arriveMin;
            stop.departMin = stop.arriveMin;
            now = stop.arriveMin;
            continue;
        }
        int open = p.openMin[req.weekday];
        int close = p.closeMin[req.weekday];
        stop.startMin = max(stop.arriveMin, open);   // 早到就等開門
        stop.departMin = stop.startMin + (int)(p.stayMin * s.paceFactor + 0.5);
        now = stop.departMin;
        if (open == -1 || stop.departMin > close) {
            return p.name + " " + clockText(close) + " 關門，待不滿";
        }
    }
    if (now > req.endMin) {
        return "超過結束時間（" + clockText(now) + " 才結束）";
    }
    return "";
}

void TripSession::finish(Itinerary& it, const TripRequest& req, const Settings& s) {
    // 精確重算。走不完的話（車程記住時對齊到 10 分鐘，精確算可能晚幾分鐘），
    // 拿掉分數最低、不是一定要去的景點再算，直到走得完
    string problem = retime(it, req, s);
    while (problem != "") {
        int worst = -1;                              // 要拿掉的那一站
        double worstScore = 0;
        for (int i = 0; i < (int)it.stops.size(); i++) {
            const ItineraryStop& stop = it.stops[i];
            if (stop.kind != ItineraryStop::Spot || req.mustGo.count(stop.placeId) > 0) {
                continue;                            // 不是景點，或是一定要去的：不能拿
            }
            double sc = rec_.score(data_.place(stop.placeId), req, s);
            if (worst == -1 || sc < worstScore) {
                worst = i;
                worstScore = sc;
            }
        }
        if (worst == -1) {                           // 沒有可以拿的：留著，下面加提醒
            break;
        }
        it.totalScore -= worstScore - s.perStopPenalty;
        it.stops.erase(it.stops.begin() + worst);
        problem = retime(it, req, s);
    }

    cost_.fillCosts(it, data_, s);                   // 車資、門票、餐費小計

    // 給使用者的提醒
    it.warnings.clear();
    if (problem != "") {
        it.warnings.push_back("照實際班次算，" + problem + "，可能要調整");
    }
    bool anySpot = false, anyBus = false, anyEstimated = false;
    for (const ItineraryStop& stop : it.stops) {
        if (stop.kind == ItineraryStop::Spot) anySpot = true;
    }
    for (const Leg& leg : it.legs) {
        for (const Segment& seg : leg.segments) {
            if (seg.mode == "bus") anyBus = true;
            if (seg.lineName.find("（班次估計）") != string::npos) anyEstimated = true;
        }
    }
    if (!anySpot) {
        it.warnings.push_back("行程裡沒有景點");
    }
    int total = it.fareTotal + it.ticketTotal + it.mealTotal;
    if (req.budget != -1 && total > req.budget) {    // 選了忽略預算才會走到這裡
        it.warnings.push_back("超過預算 " + to_string(total - req.budget) + " 元");
    }
    if (s.ignoreMeal) {
        it.warnings.push_back("沒有安排吃飯時間（你選了不吃）");
    }
    if (anyEstimated) {
        it.warnings.push_back("有些公車沒有班表，班次是估計的（06:00～22:00 每 30 分鐘一班），出發前請查公車動態");
    }
    if (anyBus) {
        it.warnings.push_back("公車車資還沒算（票價表還沒做），車資小計是 0 元");
    }
}

void TripSession::saveRound(const Itinerary& it) {
    // 這一輪行程裡的景點全部變成一定要去，下一輪才會留下；順序記在 keptOrder
    draft_.request.mustGo.clear();
    draft_.request.keptOrder.clear();
    for (const ItineraryStop& stop : it.stops) {
        if (stop.kind == ItineraryStop::Spot) {
            draft_.request.mustGo.insert(stop.placeId);
            draft_.request.keptOrder.push_back(stop.placeId);
        }
    }
    draft_.itinerary = it;
    history_.push_back(draft_);                      // 存成新的一輪
    justAdded_.clear();
    hasDraft_ = false;
}
