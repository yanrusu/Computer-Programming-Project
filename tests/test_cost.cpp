// CostCalculator 的測試：車資、門票、餐費三個小計。
// 票價表還沒做，公車車資一律 0 元；這裡測的是加總有沒有對。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "cost/cost_calculator.h"

using namespace std;

TEST_CASE("fillCosts：門票只算景點、一餐 250 元、車資是每段加起來") {
    vector<Place> places(3);
    places[0].name = "起點";
    places[1].name = "有門票的景點";
    places[1].ticket = 100;
    places[2].name = "另一個景點";
    places[2].ticket = 50;
    DataStore data;
    data.setPlaces(places);

    Itinerary it;
    ItineraryStop st;
    st.kind = ItineraryStop::Start;  st.placeId = 0; it.stops.push_back(st);
    st.kind = ItineraryStop::Spot;   st.placeId = 1; it.stops.push_back(st);
    st.kind = ItineraryStop::Meal;   st.placeId = -1; it.stops.push_back(st);
    st.kind = ItineraryStop::Spot;   st.placeId = 2; it.stops.push_back(st);
    st.kind = ItineraryStop::Meal;   st.placeId = -1; st.isDinner = true; it.stops.push_back(st);
    st.kind = ItineraryStop::End;    st.placeId = 0; it.stops.push_back(st);
    it.legs.resize(5);
    it.legs[0].fare = 15;                          // 假裝有車資，測加總
    it.legs[3].fare = 20;

    CostCalculator cost;
    Settings s;
    cost.fillCosts(it, data, s);
    CHECK(it.fareTotal == 35);
    CHECK(it.ticketTotal == 150);                  // 起點、終點的門票不算
    CHECK(it.mealTotal == 2 * s.lunchCost);        // 午餐＋晚餐
}

TEST_CASE("票價表還沒做：每段都是 0 元") {
    CostCalculator cost;
    CHECK(cost.loadFares("data/csv"));
    CHECK(cost.rideFare(3, 10, 20) == 0);
    CHECK(cost.rideFare(-1, -1, -1) == 0);         // 走路、YouBike
}
