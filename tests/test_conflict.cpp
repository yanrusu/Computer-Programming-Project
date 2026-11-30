// D4 Planner::mustGoCheck 的測試。
// 資料是教學 10 附錄 B 的例子一（planning_fixture.h），答案在教學 10 第 12 節。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "planner/planner.h"
#include "planning_fixture.h"

using namespace std;

// 把順序裡每一站的地點編號拿出來，方便比對
static vector<int> idsOf(const vector<ItineraryStop>& stops) {
    vector<int> ids;
    for (const ItineraryStop& st : stops) ids.push_back(st.placeId);
    return ids;
}

TEST_CASE("D4 排不下：說出最早幾點結束、差幾分鐘") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {1, 2, 3, 4};             // 台中州廳、審計新村、國美館、第二市場
    Settings s;
    s.ignoreMeal = true;                   // 例子一沒有吃飯站

    // 教學：最早 台中車站 → 國美館 → 審計新村 → 台中州廳 → 第二市場 → 台中車站，13:56 結束，差 26 分鐘
    MustGoCheck mc = planner.mustGoCheck(req, s);
    CHECK_FALSE(mc.ok);
    CHECK(mc.earliestEnd == 836);
    CHECK(idsOf(mc.bestOrder) == vector<int>{0, 3, 2, 1, 4, 0});
    REQUIRE(mc.conflicts.size() == 1);
    CHECK(mc.conflicts[0].type == Conflict::TimeShort);
    CHECK(mc.conflicts[0].amount == 26);
}

TEST_CASE("D4 排得下：給最早結束的順序") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {1, 2, 3, 4};
    req.endMin = 900;                      // 放寬到 15:00
    Settings s;
    s.ignoreMeal = true;

    MustGoCheck mc = planner.mustGoCheck(req, s);
    CHECK(mc.ok);
    CHECK(mc.conflicts.empty());
    CHECK(mc.earliestEnd == 836);
    CHECK(idsOf(mc.bestOrder) == vector<int>{0, 3, 2, 1, 4, 0});
}

TEST_CASE("D4 超過上限：上一輪留下的照原順序，只窮舉新的") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {1, 2, 3, 4};
    req.keptOrder = {1, 3};                // 上一輪留下：台中州廳 → 國美館
    Settings s;
    s.ignoreMeal = true;
    s.maxMustGo = 3;                       // 為了用小例子示範，上限改成 3（真的是 8）

    // 教學：台中車站 → 台中州廳 → 國美館 → 審計新村 → 第二市場 → 台中車站，13:57，差 27 分鐘
    MustGoCheck mc = planner.mustGoCheck(req, s);
    CHECK_FALSE(mc.ok);
    CHECK(mc.earliestEnd == 837);
    CHECK(idsOf(mc.bestOrder) == vector<int>{0, 1, 3, 2, 4, 0});
    REQUIRE(mc.conflicts.size() == 1);
    CHECK(mc.conflicts[0].amount == 27);
}

TEST_CASE("D4 吃飯站也一起排") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {3};                      // 只有國美館
    req.endMin = 1020;                     // 9:00～17:00，要吃午餐

    // 國美館 9:25～10:55，午餐等到 11:30、12:45 吃完，13:10 回到台中車站
    MustGoCheck mc = planner.mustGoCheck(req, Settings());
    CHECK(mc.ok);
    REQUIRE(mc.bestOrder.size() == 4);
    CHECK(mc.bestOrder[1].placeId == 3);
    CHECK(mc.bestOrder[2].kind == ItineraryStop::Meal);
    CHECK(mc.earliestEnd == 790);
    CHECK(mc.minCost == 250);
}

TEST_CASE("D4 開放時間撞在一起：找出是哪幾個景點") {
    vector<Place> places = exampleOneData().places();
    places[1].closeMin[0] = 600;           // 台中州廳 9:00～10:00
    places[3].closeMin[0] = 660;           // 國美館 9:00～11:00，待 90 分鐘：自己去剛好來得及，兩個一起就不行
    DataStore data;
    data.setPlaces(places);
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {1, 3, 5};                // 台中州廳、國美館、草悟道
    Settings s;
    s.ignoreMeal = true;

    MustGoCheck mc = planner.mustGoCheck(req, s);
    CHECK_FALSE(mc.ok);
    REQUIRE(mc.conflicts.size() == 1);
    CHECK(mc.conflicts[0].type == Conflict::OpeningClash);
    CHECK(mc.conflicts[0].places == vector<int>{1, 3});   // 草悟道全天開，跟它無關
}

TEST_CASE("D4 沒時間吃飯") {
    vector<Place> places = exampleOneData().places();
    places[3].openMin[0] = 660;            // 國美館 11:00～14:00，要待滿 3 小時，把午餐時段全佔了
    places[3].closeMin[0] = 840;
    places[3].stayMin = 180;
    DataStore data;
    data.setPlaces(places);
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {3};
    req.endMin = 1080;

    MustGoCheck mc = planner.mustGoCheck(req, Settings());
    CHECK_FALSE(mc.ok);
    REQUIRE(mc.conflicts.size() == 1);
    CHECK(mc.conflicts[0].type == Conflict::NoMealTime);
}

TEST_CASE("D4 超過預算") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable(), 15);   // 每段 15 元
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.mustGo = {3};
    req.budget = 20;                       // 來回就要 30 元
    Settings s;
    s.ignoreMeal = true;

    MustGoCheck mc = planner.mustGoCheck(req, s);
    CHECK_FALSE(mc.ok);
    REQUIRE(mc.conflicts.size() == 1);
    CHECK(mc.conflicts[0].type == Conflict::OverBudget);
    CHECK(mc.conflicts[0].amount == 10);

    s.ignoreBudget = true;                 // 選擇忽略預算就排得下
    CHECK(planner.mustGoCheck(req, s).ok);
}
