// TransitRouter 的測試。資料是 tests/fixtures/transit/ 的手寫小路網（教學 10 第 3-5 節的例子），
// 圖和手算的答案寫在那個資料夾的 README.md。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <filesystem>
#include <string>
#include <vector>
#include "cost/cost_calculator.h"
#include "data/data_store.h"
#include "street/street_router.h"
#include "transit/transit_router.h"

using namespace std;

static const string TRANSIT_DIR = string(FIXTURE_DIR) + "/transit";   // 測試資料
static const string CACHE_DIR = string(FIXTURE_DIR) + "/cache";       // build 會把步行邊快取寫在這裡

// 兩個地點：0 家、1 國美館
static DataStore makePlaces() {
    vector<Place> places(2);
    places[0].name = "家";
    places[0].lat = 24.1000;
    places[0].lon = 120.6000;
    places[1].name = "國美館";
    places[1].lat = 24.1000;
    places[1].lon = 120.6628;
    DataStore data;
    data.setPlaces(places);
    return data;
}

// 把要用的東西都準備好：讀街道、建交通圖
struct World {
    DataStore data = makePlaces();
    StreetRouter street;
    CostCalculator cost;
    TransitRouter transit;
    bool ok = false;

    World() {
        filesystem::remove_all(CACHE_DIR);           // 每次都從沒有快取開始，測試才不會互相影響
        ok = street.load(TRANSIT_DIR) && transit.build(data, street, cost, TRANSIT_DIR);
    }
};

TEST_CASE("travelDetail：平日 9:03 出發，走路 → 300 路 → 75 路 → 走路，9:39 到") {
    World w;
    REQUIRE(w.ok);
    Leg leg = w.transit.travelDetail(0, 1, 543);

    CHECK(leg.departMin == 543);
    CHECK(leg.arriveMin == 579);                     // 9:39
    REQUIRE(leg.segments.size() == 4);

    CHECK(leg.segments[0].mode == "walk");           // 9:03～9:08 家 → 甲
    CHECK(leg.segments[0].departMin == 543);
    CHECK(leg.segments[0].arriveMin == 548);
    CHECK(leg.segments[0].fromName == "家");
    CHECK(leg.segments[0].toName == "甲");
    CHECK(leg.segments[0].path.front() == make_pair(24.1, 120.6));   // 線從家開始

    CHECK(leg.segments[1].mode == "bus");            // 9:15～9:25 300 路 甲 → 乙
    CHECK(leg.segments[1].lineName == "300 往丙");
    CHECK(leg.segments[1].departMin == 555);
    CHECK(leg.segments[1].arriveMin == 565);
    CHECK(leg.segments[1].fromName == "甲");
    CHECK(leg.segments[1].toName == "乙");
    CHECK(leg.segments[1].path.size() == 3);         // 從路線形狀切出甲到乙那一截

    CHECK(leg.segments[2].mode == "bus");            // 9:30～9:35 75 路 乙 → 丙（換車要等）
    CHECK(leg.segments[2].lineName == "75 往丙（班次估計）");
    CHECK(leg.segments[2].departMin == 570);
    CHECK(leg.segments[2].arriveMin == 575);
    CHECK(leg.segments[2].path.size() == 2);         // 沒有形狀，用站牌連線

    CHECK(leg.segments[3].mode == "walk");           // 9:35～9:39 丙 → 國美館
    CHECK(leg.segments[3].arriveMin == 579);
    CHECK(leg.segments[3].toName == "國美館");
}

TEST_CASE("travel：出發時間往後對齊到 10 分鐘，分鐘數從真正的出發時間算") {
    World w;
    REQUIRE(w.ok);

    // 9:03 當作 9:10 出發：9:15 到甲，搭 9:30 的 300，9:40 到乙，換 9:45 的 75，9:50 到丙，9:54 到
    TravelInfo t = w.transit.travel(0, 1, 543);
    CHECK(t.reachable);
    CHECK(t.minutes == 51);                          // 9:54 - 9:03
    CHECK(w.transit.travel(0, 1, 547).minutes == 47);   // 同一個時段，直接用記住的：9:54 - 9:07

    TravelInfo same = w.transit.travel(1, 1, 600);   // 同一個地點
    CHECK(same.reachable);
    CHECK(same.minutes == 0);
}

TEST_CASE("假日用假日班表、不能搭公車就到不了") {
    World w;
    REQUIRE(w.ok);

    // 星期日：300 路 10:00 才有車，75 路沒有車。9:08 到甲，等到 10:00，10:25 到丙，10:29 到
    w.transit.setDay(0, false);
    CHECK(w.transit.travelDetail(0, 1, 543).arriveMin == 629);

    // 沒勾公車：只能走路，甲到丙走不到
    w.transit.setDay(1, false);
    TripRequest req;
    req.allowBus = false;
    w.transit.setOptions(req, Settings());
    CHECK_FALSE(w.transit.travel(0, 1, 543).reachable);
    CHECK(w.transit.travelDetail(0, 1, 543).arriveMin == -1);

    // 改回可以搭公車
    req.allowBus = true;
    w.transit.setOptions(req, Settings());
    CHECK(w.transit.travel(0, 1, 543).reachable);
}

TEST_CASE("步行邊會存成快取檔，第二次 build 直接讀，結果一樣") {
    World first;
    REQUIRE(first.ok);
    CHECK(filesystem::exists(CACHE_DIR + "/street_edges_cache.csv"));

    // 第二個 TransitRouter：快取檔已經在了，build 直接讀它
    TransitRouter second;
    REQUIRE(second.build(first.data, first.street, first.cost, TRANSIT_DIR));
    Leg a = first.transit.travelDetail(0, 1, 543);
    Leg b = second.travelDetail(0, 1, 543);
    CHECK(b.arriveMin == a.arriveMin);
    CHECK(b.segments.size() == a.segments.size());
    CHECK(b.segments[0].path.size() == a.segments[0].path.size());   // 畫線用的最近路口也有存
}

TEST_CASE("沒有街道資料就 build 不起來") {
    filesystem::remove_all(CACHE_DIR);
    DataStore data = makePlaces();
    StreetRouter empty;                              // 沒有 load
    CostCalculator cost;
    TransitRouter transit;
    CHECK_FALSE(transit.build(data, empty, cost, TRANSIT_DIR));
}
