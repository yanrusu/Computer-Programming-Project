// FakeTravel 的測試：用直線距離假裝車程，數字要大致合理。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "data/data_store.h"
#include "transit/fake_travel.h"

using namespace std;

// 三個地點：台中車站、國美館（直線約 2.4 公里）、台中州廳（離台中車站約 0.7 公里）
static DataStore makeData() {
    vector<Place> places(3);
    places[0].name = "台中車站";
    places[0].lat = 24.1372;
    places[0].lon = 120.6869;
    places[1].name = "國美館";
    places[1].lat = 24.1410;
    places[1].lon = 120.6633;
    places[2].name = "台中州廳";
    places[2].lat = 24.1418;
    places[2].lon = 120.6818;
    DataStore data;
    data.setPlaces(places);
    return data;
}

TEST_CASE("同一個地點：0 分鐘、0 元") {
    DataStore data = makeData();
    FakeTravel fake(data);
    TravelInfo t = fake.travel(1, 1, 540);
    CHECK(t.reachable);
    CHECK(t.minutes == 0);
    CHECK(t.fare == 0);
}

TEST_CASE("1 公里內當走路，不用錢") {
    DataStore data = makeData();
    FakeTravel fake(data);
    TravelInfo t = fake.travel(0, 2, 540);           // 約 0.73 公里 × 15 = 10.9 → 11 分鐘
    CHECK(t.reachable);
    CHECK(t.minutes == 11);
    CHECK(t.fare == 0);
}

TEST_CASE("超過 1 公里當搭車：等 10 分鐘＋每公里 4 分鐘，20 元") {
    DataStore data = makeData();
    FakeTravel fake(data);
    TravelInfo t = fake.travel(0, 1, 540);           // 約 2.43 公里：10 + 9.7 = 19.7 → 20 分鐘
    CHECK(t.minutes == 20);
    CHECK(t.fare == 20);
    CHECK(fake.travel(1, 0, 540).minutes == 20);     // 反過來一樣
}

TEST_CASE("travelDetail：一小段，時間和車資跟 travel 一樣") {
    DataStore data = makeData();
    FakeTravel fake(data);
    Leg leg = fake.travelDetail(0, 1, 540);
    REQUIRE(leg.segments.size() == 1);
    CHECK(leg.segments[0].mode == "bus");
    CHECK(leg.departMin == 540);
    CHECK(leg.arriveMin == 560);
    CHECK(leg.fare == 20);
    CHECK(leg.segments[0].path.size() == 2);         // 起點和終點，畫成直線

    CHECK(fake.travelDetail(0, 2, 540).segments[0].mode == "walk");
}
