#pragma once
// 排行程測試共用的小資料：教學 10 附錄 B 的例子一（跟教學 07 同一組景點和車程表）。
// 答案都在教學裡手算過，測試直接對答案。

#include <vector>
#include "data/data_store.h"
#include "transit/travel_oracle.h"

// 用一張固定的表回答車程：table[a][b] = a 到 b 要幾分鐘，不看出發時間。
// 每段車資都是 fare 元（預設 0）。
class TableTravel : public TravelOracle {
public:
    TableTravel(const std::vector<std::vector<int>>& table, int fare = 0)
        : table_(table), fare_(fare) {}

    TravelInfo travel(int fromPlace, int toPlace, int departMin) override {
        (void)departMin;
        TravelInfo info;
        info.reachable = true;
        info.minutes = table_[fromPlace][toPlace];
        info.fare = (fromPlace == toPlace) ? 0 : fare_;
        return info;
    }

    Leg travelDetail(int fromPlace, int toPlace, int departMin) override {
        TravelInfo info = travel(fromPlace, toPlace, departMin);
        Leg leg;
        leg.departMin = departMin;
        leg.arriveMin = departMin + info.minutes;
        leg.fare = info.fare;
        return leg;
    }

private:
    std::vector<std::vector<int>> table_;
    int fare_;
};

// 例子一的 6 個地點，每天開放時間都一樣
//   0 台中車站（起點、終點）  1 台中州廳 9:00～17:00 待 40 分
//   2 審計新村 11:00～21:00 待 60 分   3 國美館 9:00～17:00 待 90 分
//   4 第二市場 7:00～14:00 待 45 分    5 草悟道 全天 待 30 分
inline DataStore exampleOneData() {
    const char* names[6] = {"台中車站", "台中州廳", "審計新村", "國美館", "第二市場", "草悟道"};
    int open[6] = {0, 540, 660, 540, 420, 0};
    int close[6] = {1440, 1020, 1260, 1020, 840, 1440};
    int stay[6] = {0, 40, 60, 90, 45, 30};
    std::vector<Place> places(6);
    for (int i = 0; i < 6; i++) {
        places[i].name = names[i];
        for (int d = 0; d < 7; d++) {
            places[i].openMin[d] = open[i];
            places[i].closeMin[d] = close[i];
        }
        places[i].stayMin = stay[i];
    }
    DataStore data;
    data.setPlaces(places);
    return data;
}

// 例子一的車程表（分鐘）
inline std::vector<std::vector<int>> exampleOneTable() {
    return {
        {0, 10, 20, 25, 8, 22},
        {10, 0, 12, 20, 6, 15},
        {20, 12, 0, 10, 14, 8},
        {25, 20, 10, 0, 22, 9},
        {8, 6, 14, 22, 0, 16},
        {22, 15, 8, 9, 16, 0},
    };
}

// 9:00 從台中車站出發、13:30 前回到台中車站，星期日，不吃飯（例子一沒有吃飯站）
inline TripRequest exampleOneRequest() {
    TripRequest req;
    req.startPlace = 0;
    req.endPlace = 0;
    req.weekday = 0;
    req.startMin = 540;
    req.endMin = 810;
    return req;
}

// 做一站
inline ItineraryStop stopOf(ItineraryStop::Kind kind, int placeId) {
    ItineraryStop stop;
    stop.kind = kind;
    stop.placeId = placeId;
    return stop;
}

// 照景點編號做一個順序：起點 → 這些景點 → 終點（都是台中車站 0）
inline std::vector<ItineraryStop> routeOf(const std::vector<int>& spots) {
    std::vector<ItineraryStop> route;
    route.push_back(stopOf(ItineraryStop::Start, 0));
    for (int id : spots) route.push_back(stopOf(ItineraryStop::Spot, id));
    route.push_back(stopOf(ItineraryStop::End, 0));
    return route;
}
