#pragma once
// TransitRouter：真的交通。
// 用公車時刻表算出「幾點從 A 出發，最早幾點到 B、怎麼搭」。
// 只有走路、YouBike、公車，沒有捷運和台鐵；路線一律選最早到的。
// 走路和騎車的距離用 StreetRouter 量，車資問 CostCalculator，自己不讀票價。
//
// 誰會用它：做好之後取代 FakeTravel，D1 和 TripSession 透過 TravelOracle 問它。

#include <map>
#include <string>
#include <utility>
#include <vector>
#include "cost/cost_calculator.h"
#include "data/data_store.h"
#include "data/types.h"
#include "street/street_router.h"
#include "transit/travel_oracle.h"

class TransitRouter : public TravelOracle {
public:
    // 讀公車、YouBike 的 CSV 建交通圖，程式一開始呼叫一次。
    // data、street、cost 會被記起來，之後算車程、車資時要用。
    // 步行邊、YouBike 邊第一次會用 StreetRouter 算，存成 csvDir/../cache/street_edges_cache.csv，之後直接讀。
    // 回傳：CSV 讀成功、街道也有資料才是 true
    bool build(const DataStore& data, const StreetRouter& street,
               const CostCalculator& cost, const std::string& csvDir);

    // 設定星期幾、是不是假日，決定用平日還是假日的班表
    void setDay(int weekday, bool isHoliday);

    // 設定可以搭哪些交通（公車、YouBike），還有轉乘緩衝、記住車程的時段長度
    void setOptions(const TripRequest& req, const Settings& s);

    // 把記住的車程全部清掉。換日期、換交通方式之後要呼叫
    void clearCache();

    // fromPlace 在 departMin 出發，最早幾分鐘後到 toPlace、多少錢
    TravelInfo travel(int fromPlace, int toPlace, int departMin) override;

    // 同一段的完整交通：每一小段搭什麼、在哪上下車、幾點、多少錢、地圖上的線
    Leg travelDetail(int fromPlace, int toPlace, int departMin) override;

private:
    // build 的時候才拿得到，所以用指標記起來（一開始是 nullptr，表示還沒 build）
    const DataStore* data_ = nullptr;
    const StreetRouter* street_ = nullptr;
    const CostCalculator* cost_ = nullptr;

    // ----- 交通圖（路線節點圖，教學 10 第 3-4 節）-----
    // 點的編號：地點 0 ~ P-1、站牌 P ~ P+S-1、YouBike 站接在後面（這三種合稱「點」），最後是路線點。
    struct Edge {
        enum Type { Walk, Bike, Board, Ride, Alight };   // 走路、騎 YouBike、上車、坐車、下車
        int to = 0;                 // 走到哪個點
        Type type = Walk;           // 哪一種邊
        int minutes = 0;            // 走路、騎車、坐車：固定幾分鐘
        int route = -1;             // 上車邊：哪條路線
        int seq = -1;               // 上車邊：在這條路線的第幾站上車
    };
    std::vector<std::vector<Edge>> adj_;      // adj_[點] = 從這個點出去的邊

    int placeCount_ = 0;                      // 地點有幾個（P）
    int stopCount_ = 0;                       // 公車站牌有幾個（S）
    int bikeCount_ = 0;                       // YouBike 站有幾個

    std::vector<std::string> stopName_;       // 站牌名稱
    std::vector<double> stopLat_, stopLon_;   // 站牌座標
    std::vector<std::string> bikeName_;       // YouBike 站名稱
    std::vector<double> bikeLat_, bikeLon_;   // YouBike 站座標

    std::vector<std::string> routeName_;      // 路線名稱，例如「300 往臺中車站」
    std::vector<bool> routeEstimated_;        // 這條路線的班次是不是估計的
    std::vector<std::vector<int>> routeStops_;     // routeStops_[路線][k] = 第 k 站是哪個站牌（0 ~ S-1）
    std::vector<std::vector<int>> routeOffset_;    // routeOffset_[路線][k] = 第一站發車後幾分鐘到第 k 站
    std::vector<std::vector<int>> weekdayDep_;     // weekdayDep_[路線] = 平日第一站的發車時間（排好序）
    std::vector<std::vector<int>> holidayDep_;     // holidayDep_[路線] = 假日第一站的發車時間（排好序）
    std::vector<int> routeNodeStart_;              // 路線 r 第 0 站的路線點編號，第 k 站就是它 + k
    std::vector<std::vector<std::pair<double, double>>> routeShape_;   // 路線形狀，畫地圖用

    std::vector<int> pointStreetNode_;        // 每個點最近的路口，畫走路的線用

    // ----- 設定（setDay、setOptions 會改）-----
    bool holiday_ = false;                    // 用假日班表
    bool allowBus_ = true;                    // 可以搭公車
    bool allowBike_ = true;                   // 可以騎 YouBike
    int transferBuffer_ = Settings().transferBuffer;   // 上車前多留幾分鐘（預設跟 Settings 一樣）
    int slotMin_ = Settings().slotMin;                 // 記住車程時，出發時間往後對齊到幾分鐘

    // 記住的車程：（出發地點, 對齊後的出發時間）→ 到每個地點的結果
    std::map<std::pair<int, int>, std::vector<TravelInfo>> cache_;

    // ----- 只有 transit_router.cpp 自己用的函式 -----
    bool buildStreetEdges(const std::string& cacheFile);           // 建步行邊、YouBike 邊（有快取就讀）
    void addEdge(int from, const Edge& e);                         // 加一條邊
    int edgeArrive(const Edge& e, int t) const;                    // t 走上這條邊，幾點到另一頭
    void runDijkstra(int fromPlace, int departMin, int stopNode,
                     std::vector<int>& arrive, std::vector<int>& prevNode,
                     std::vector<int>& prevEdge) const;            // 看時刻的 Dijkstra
    int pathFare(int target, const std::vector<int>& prevNode,
                 const std::vector<int>& prevEdge) const;          // 沿著 prev 倒推，算車資
    double pointLat(int p) const;                                  // 點的緯度
    double pointLon(int p) const;                                  // 點的經度
    std::string pointName(int p) const;                            // 點的名稱
    std::vector<std::pair<double, double>> walkPath(int from, int to) const;   // 兩個點之間沿街道的線
    std::vector<std::pair<double, double>> busPath(int route, int k1, int k2) const;   // 搭車段的線
};
