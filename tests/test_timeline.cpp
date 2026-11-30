// D1 Planner::check 和 D2 Planner::mealSlots 的測試。
// 資料是教學 10 附錄 B 的例子一（planning_fixture.h），答案都手算過。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "planner/planner.h"
#include "planning_fixture.h"

using namespace std;

TEST_CASE("D1 走得完：照教學的例子，每站時間都對") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);

    // 台中車站 → 第二市場 → 台中州廳 → 草悟道 → 審計新村 → 台中車站
    CheckResult r = planner.check(routeOf({4, 1, 5, 2}), exampleOneRequest(), Settings());
    REQUIRE(r.ok);
    CHECK(r.timed[1].arriveMin == 548);    // 9:08 到第二市場
    CHECK(r.timed[1].departMin == 593);    // 9:53 離開
    CHECK(r.timed[2].arriveMin == 599);    // 9:59 到台中州廳
    CHECK(r.timed[3].arriveMin == 654);    // 10:54 到草悟道
    CHECK(r.timed[4].arriveMin == 692);    // 11:32 到審計新村
    CHECK(r.timed[4].startMin == 692);     // 已經開門，不用等
    CHECK(r.endMin == 772);                // 12:52 回到台中車站
    CHECK(r.timed[5].departMin == 772);    // 終點：到了就結束
}

TEST_CASE("D1 早到等開門") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);

    // 先去審計新村：9:20 到，等到 11:00 開門，12:00 離開，12:20 回到台中車站
    CheckResult r = planner.check(routeOf({2}), exampleOneRequest(), Settings());
    REQUIRE(r.ok);
    CHECK(r.timed[1].arriveMin == 560);
    CHECK(r.timed[1].startMin == 660);
    CHECK(r.timed[1].departMin == 720);
    CHECK(r.endMin == 740);
}

TEST_CASE("D1 待不滿就關門、公休") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);

    // 13:20 出發去第二市場：13:28 到，待 45 分鐘要 14:13，但 14:00 關門
    TripRequest req = exampleOneRequest();
    req.startMin = 800;
    req.endMin = 1440;
    CheckResult r = planner.check(routeOf({4}), req, Settings());
    CHECK_FALSE(r.ok);
    CHECK(r.reason.find("第二市場") != string::npos);
    CHECK(r.reason.find("14:00") != string::npos);

    // 星期一國美館公休
    vector<Place> places = data.places();
    places[3].openMin[1] = -1;
    places[3].closeMin[1] = -1;
    DataStore closedData;
    closedData.setPlaces(places);
    Planner planner2(closedData, travel, rec);
    TripRequest monday = exampleOneRequest();
    monday.weekday = 1;
    CheckResult r2 = planner2.check(routeOf({3}), monday, Settings());
    CHECK_FALSE(r2.ok);
    CHECK(r2.reason.find("公休") != string::npos);
}

TEST_CASE("D1 超過結束時間") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);

    // 同一組景點換個順序：台中車站 → 審計新村 → 第二市場 → 台中州廳 → 草悟道 → 台中車站，14:52 才回來
    CheckResult r = planner.check(routeOf({2, 4, 1, 5}), exampleOneRequest(), Settings());
    CHECK_FALSE(r.ok);
    CHECK(r.endMin == 892);
    CHECK(r.reason.find("超過結束時間") != string::npos);
}

TEST_CASE("D1 有終點、沒終點") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();

    // 有終點（國美館）：台中州廳 9:10 到、9:50 離開，10:10 到國美館就結束
    vector<ItineraryStop> withEnd;
    withEnd.push_back(stopOf(ItineraryStop::Start, 0));
    withEnd.push_back(stopOf(ItineraryStop::Spot, 1));
    withEnd.push_back(stopOf(ItineraryStop::End, 3));
    CheckResult r = planner.check(withEnd, req, Settings());
    REQUIRE(r.ok);
    CHECK(r.endMin == 610);

    // 沒終點：結束在最後一站的離開時間 9:50
    vector<ItineraryStop> noEnd;
    noEnd.push_back(stopOf(ItineraryStop::Start, 0));
    noEnd.push_back(stopOf(ItineraryStop::Spot, 1));
    req.endPlace = -1;
    CheckResult r2 = planner.check(noEnd, req, Settings());
    REQUIRE(r2.ok);
    CHECK(r2.endMin == 590);
}

TEST_CASE("D1 吃飯站：在上一站附近吃，太早就等，錯過就不行") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.endMin = 1440;

    // 台中車站 → 第二市場（9:08～9:53）→ 午餐 → 台中州廳 → 台中車站
    vector<ItineraryStop> route = routeOf({4, 1});
    route.insert(route.begin() + 2, stopOf(ItineraryStop::Meal, -1));
    CheckResult r = planner.check(route, req, Settings());
    REQUIRE(r.ok);
    CHECK(r.timed[2].arriveMin == 593);    // 9:53 離開第二市場就「到」吃飯站，不用車程
    CHECK(r.timed[2].startMin == 690);     // 等到 11:30 才開始吃
    CHECK(r.timed[2].departMin == 765);    // 吃 60 分鐘＋緩衝 15 分鐘，12:45
    CHECK(r.timed[3].arriveMin == 771);    // 從第二市場走到台中州廳 6 分鐘，12:51
    CHECK(r.endMin == 821);                // 13:31 離開台中州廳，13:41 回到台中車站
    CHECK(r.cost == 250);                  // 餐費

    // 13:40 才出發：午餐 13:30 前要開始吃，趕不上
    TripRequest late = req;
    late.startMin = 820;
    vector<ItineraryStop> lateRoute;
    lateRoute.push_back(stopOf(ItineraryStop::Start, 0));
    lateRoute.push_back(stopOf(ItineraryStop::Meal, -1));
    CheckResult r2 = planner.check(lateRoute, late, Settings());
    CHECK_FALSE(r2.ok);
    CHECK(r2.reason.find("午餐") != string::npos);

    // 晚餐用晚餐時段：16:00 出發，等到 17:30 開始吃
    ItineraryStop dinner = stopOf(ItineraryStop::Meal, -1);
    dinner.isDinner = true;
    vector<ItineraryStop> dinnerRoute;
    dinnerRoute.push_back(stopOf(ItineraryStop::Start, 0));
    dinnerRoute.push_back(dinner);
    TripRequest evening = req;
    evening.startMin = 960;
    CheckResult r3 = planner.check(dinnerRoute, evening, Settings());
    REQUIRE(r3.ok);
    CHECK(r3.timed[1].startMin == 1050);
}

TEST_CASE("D1 預算：車資＋門票＋餐費，可以選擇忽略") {
    vector<Place> places = exampleOneData().places();
    places[3].ticket = 100;                // 國美館門票 100 元
    DataStore data;
    data.setPlaces(places);
    TableTravel travel(exampleOneTable(), 15);   // 每段車資 15 元
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();

    // 台中車站 → 國美館 → 台中車站：車資 15 × 2 + 門票 100 = 130 元
    req.budget = 200;
    CheckResult ok = planner.check(routeOf({3}), req, Settings());
    REQUIRE(ok.ok);
    CHECK(ok.cost == 130);

    req.budget = 100;
    CheckResult over = planner.check(routeOf({3}), req, Settings());
    CHECK_FALSE(over.ok);
    CHECK(over.reason.find("超過預算 30 元") != string::npos);

    Settings ignore;
    ignore.ignoreBudget = true;
    CHECK(planner.check(routeOf({3}), req, ignore).ok);
}

TEST_CASE("D1 步調：悠閒時停留 × 1.25") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    Settings relaxed;
    relaxed.paceFactor = 1.25;

    // 台中州廳待 40 × 1.25 = 50 分鐘：9:10 到，10:00 離開
    CheckResult r = planner.check(routeOf({1}), exampleOneRequest(), relaxed);
    REQUIRE(r.ok);
    CHECK(r.timed[1].departMin == 600);
}

TEST_CASE("D2 要吃哪幾餐：跟用餐時段重疊 60 分鐘以上才吃") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    Recommender rec(data);
    Planner planner(data, travel, rec);
    TripRequest req;
    Settings s;

    req.startMin = 540;                    // 9:00～17:00：午餐重疊 120 分鐘，要吃；晚餐 0
    req.endMin = 1020;
    vector<ItineraryStop> meals = planner.mealSlots(req, s);
    REQUIRE(meals.size() == 1);
    CHECK(meals[0].kind == ItineraryStop::Meal);
    CHECK(meals[0].placeId == -1);
    CHECK(meals[0].isDinner == false);

    req.endMin = 720;                      // 9:00～12:00：午餐只重疊 30 分鐘，不吃
    CHECK(planner.mealSlots(req, s).empty());

    req.startMin = 780;                    // 13:00～20:00：午餐 30 不吃，晚餐 120 要吃
    req.endMin = 1200;
    meals = planner.mealSlots(req, s);
    REQUIRE(meals.size() == 1);
    CHECK(meals[0].isDinner == true);

    req.startMin = 540;                    // 9:00～20:00：兩餐都吃，午餐在前
    meals = planner.mealSlots(req, s);
    REQUIRE(meals.size() == 2);
    CHECK(meals[0].isDinner == false);
    CHECK(meals[1].isDinner == true);

    s.ignoreMeal = true;                   // 選擇不吃飯
    CHECK(planner.mealSlots(req, s).empty());
}
