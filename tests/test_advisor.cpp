// Advisor 的測試：D5 建議、D6 就近替換、D7 時間條。
// 資料是教學 10 附錄 B 的例子一（planning_fixture.h）。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <algorithm>
#include <vector>
#include "planner/advisor.h"
#include "planning_fixture.h"

using namespace std;

TEST_CASE("D5：每個建議套用之後都排得下，最多 3 個") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    Advisor advisor(data, travel, rec, planner);
    TripRequest req = exampleOneRequest();
    req.mustGo = {1, 2, 3, 4};                     // 跟 D4 的測試一樣：最早 13:56 結束，差 26 分鐘
    Settings s;
    s.ignoreMeal = true;

    MustGoCheck mc = planner.mustGoCheck(req, s);
    REQUIRE_FALSE(mc.ok);
    vector<Suggestion> sugs = advisor.suggest(req, s, mc.conflicts, {4});   // 第二市場是剛新增的
    REQUIRE(!sugs.empty());
    CHECK(sugs.size() <= 3);

    CHECK(sugs[0].action == Suggestion::DropNew);  // 第一個試「不加入剛新增的」
    CHECK(sugs[0].places == vector<int>{4});

    bool hasExtend = false;
    for (const Suggestion& sug : sugs) {
        TripRequest r = req;                       // 自己套用一次，確認真的排得下
        Settings t = s;
        if (sug.action == Suggestion::DropNew || sug.action == Suggestion::RemoveExisting) {
            for (int id : sug.places) r.mustGo.erase(id);
        } else if (sug.action == Suggestion::ExtendEnd) {
            r.endMin = sug.newEndMin;
            hasExtend = true;
            CHECK(sug.newEndMin == 13 * 60 + 56);  // 延到 13:56
        } else if (sug.action == Suggestion::FastPace) {
            t.paceFactor = 0.75;
        }
        CHECK(planner.mustGoCheck(r, t).ok);
        CHECK(!sug.message.empty());
    }
    CHECK(hasExtend);
}

TEST_CASE("D6：台中州廳 15 分鐘內、換了也走得完的景點") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    Advisor advisor(data, travel, rec, planner);
    TripRequest req = exampleOneRequest();
    Settings s;
    s.ignoreMeal = true;

    Itinerary it;
    it.stops = planner.check(routeOf({1}), req, s).timed;   // 台中車站 → 台中州廳 → 台中車站
    vector<int> opts = advisor.nearby(it, 1, req, s);
    sort(opts.begin(), opts.end());
    // 州廳到審計新村 12 分、第二市場 6 分、草悟道 15 分；國美館 20 分太遠
    CHECK(opts == vector<int>{2, 4, 5});

    req.dontGo.insert(4);                          // 刪掉的不放
    opts = advisor.nearby(it, 1, req, s);
    CHECK(find(opts.begin(), opts.end(), 4) == opts.end());

    CHECK(advisor.nearby(it, 0, req, s).empty());  // 起點不能換
}

TEST_CASE("D7：目前行程的時間＋每個新勾的（停留 × 步調＋20 分鐘）") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    Advisor advisor(data, travel, rec, planner);
    TripRequest req = exampleOneRequest();
    Settings s;
    s.ignoreMeal = true;

    Itinerary it;
    it.stops = planner.check(routeOf({1}), req, s).timed;   // 9:00 出發，9:10 到、9:50 離開，10:00 回到車站
    CHECK(advisor.timeBar(it, {}, s) == 60);
    CHECK(advisor.timeBar(it, {3}, s) == 60 + 90 + 20);      // 加國美館（待 90 分）
    s.paceFactor = 0.75;
    CHECK(advisor.timeBar(it, {3, 5}, s) == 60 + 68 + 20 + 23 + 20);   // 90×0.75 = 67.5 → 68、30×0.75 = 22.5 → 23
    CHECK(advisor.timeBar(Itinerary(), {5}, s) == 23 + 20);  // 還沒有行程
}
