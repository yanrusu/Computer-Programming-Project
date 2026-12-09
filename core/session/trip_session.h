#pragma once
// TripSession：服務層。畫面（console、Qt）只呼叫它，不直接碰下面的模組。
// 它記住每一輪的狀態、執行使用者的操作、決定什麼時候呼叫哪個模組。
// 自己不做計算，算東西都交給下面的模組；也不 cout，結果回傳給畫面去印。
//
// 所有模組都在這裡建一次，整個程式只有一份 TripSession，不要複製它。

#include <set>
#include <string>
#include <vector>
#include "cost/cost_calculator.h"
#include "data/data_store.h"
#include "data/types.h"
#include "planner/advisor.h"
#include "planner/planner.h"
#include "recommend/recommender.h"
#include "session/web_exporter.h"
#include "street/street_router.h"
#include "transit/transit_router.h"
#include "transit/travel_oracle.h"

class TripSession {
public:
    // 把所有模組建起來，互相接好
    TripSession();

    // 程式一開始呼叫一次：讀 CSV、建街道和交通圖（第一次要 20 秒左右，之後讀快取約 5 秒）。
    // 回傳：都成功是 true；失敗的原因看 initError()
    bool init(const std::string& csvDir);
    const std::string& initError() const;

    // ---- 開始 ----
    // 開始第一輪：用使用者的輸入排出第一份行程
    PlanResult start(const TripRequest& req, const Settings& s);

    // ---- 重排模式：下面這些都只改草稿，按「執行」（replan）才真的排 ----
    void deletePlaces(const std::vector<int>& ids);   // 刪除這些景點
    void keepOnly(const std::vector<int>& ids);       // 只留這些，其他的刪除
    void add(const std::vector<int>& ids);            // 從推薦清單新增，變成一定要去
    void replace(int stopIndex, int newPlaceId);      // 第 stopIndex 站換成 newPlaceId
    void restore(int placeId);                        // 取消刪除
    void changeSettings(const TripRequest& req, const Settings& s);  // 改時間或設定，不能改日期

    PlanResult replan();      // 按「執行」：照草稿重新排，存成新的一輪
    void discardDraft();      // 按「取消」：草稿丟掉，回到原本的行程

    // ---- 微調模式 ----
    // 拿掉這幾站，馬上套用、重算時間，不補新景點，存成新的一輪
    PlanResult trim(const std::vector<int>& removeIds);

    // ---- 排不下的時候 ----
    PlanResult applySuggestion(const Suggestion& sug);    // 套用一個建議，再排一次
    void backToEdit();                                    // 「返回修改」，草稿保留

    // ---- 回到上一輪 ----
    bool undo();              // 回到上一輪。已經是第一輪就回傳 false

    // ---- 給畫面顯示的資料 ----
    const DataStore& data() const;                    // 地點資料（唯讀）：畫面用名字找地點、印名稱
    const RoundState& draft() const;                  // 草稿（不在重排模式時就是現在這一輪）：目前的輸入、設定
    bool inDraft() const;                             // 現在是不是在重排模式（有還沒執行的修改）
    const std::set<int>& justAdded() const;           // 這一輪新指定的一定要去（每一輪最多 maxMustGo 個）
    bool canVisit(int placeId) const;                 // 這個景點這天去不去得了（去不了的畫面上顯示灰色）
    double scoreOf(int placeId) const;                // 這個景點的推薦分數（照草稿的興趣、MBTI 算）
    int roundCount() const;                           // 已經排了幾輪
    const Itinerary& itinerary() const;               // 目前這一輪的行程
    std::vector<int> recommendations() const;          // 推薦清單
    std::vector<int> deletedPlaces() const;            // 已刪除的景點（可以取消刪除）
    std::vector<int> replaceOptions(int stopIndex);    // 第 stopIndex 站可以換成哪些景點
    int timeBarMinutes(const std::vector<int>& selected) const;  // 時間條：勾了這些大概要幾分鐘

    // ---- 輸出 ----
    void exportWeb(const std::string& folder) const;  // 寫出網頁要用的資料檔（places.js、trip_data.js、routes.js）

private:
    // 注意：宣告的順序就是建立的順序，後面的會用到前面的，不要隨便換位置。
    // 由上往下就是依賴的順序：資料 → 交通 → 推薦 → 排行程 → 建議。
    DataStore data_;            // 資料
    StreetRouter street_;
    TransitRouter transit_;     // 真的交通
    TravelOracle& travel_;      // 排行程時問交通都透過它，指向 transit_（Planner、Advisor 只認得 TravelOracle）
    CostCalculator cost_;
    Recommender rec_;           // 推薦
    Planner planner_;           // 排行程 D1～D4
    Advisor advisor_;           // 建議、替換、時間條 D5～D7
    WebExporter web_;

    std::vector<RoundState> history_;   // 每一輪疊起來，最後一個是現在。回到上一輪就是 pop_back
    RoundState draft_;                  // 重排模式裡改到一半的東西
    bool hasDraft_ = false;             // 現在是不是在重排模式
    std::set<int> justAdded_;           // 這一輪剛新增的景點（D5 建議要用）
    Itinerary empty_;                   // 還沒開始排的時候，itinerary() 回傳這個空的
    std::string initError_;             // init 失敗的原因
    std::string csvDir_;                // CSV 放在哪裡（init 時記下來，寫 routes.js 要用）

    // 排好之後補上交通細節、用精確的出發時間重算每站時間、算錢、加提醒
    void finish(Itinerary& it, const TripRequest& req, const Settings& s);
    // 用 travelDetail 照精確時間重算每站時間，順便填 it.legs。
    // 回傳：走得完是空字串，走不完是原因（車程記住時是對齊到 10 分鐘算的，精確算可能晚一點）
    std::string retime(Itinerary& it, const TripRequest& req, const Settings& s);
    // 這一輪排好的行程變成下一輪的「一定要去」和「上一輪的順序」，然後存成新的一輪
    void saveRound(const Itinerary& it);
};
