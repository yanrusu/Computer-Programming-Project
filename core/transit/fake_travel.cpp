#include "transit/fake_travel.h"   // 自己的宣告

#include <cmath>    // sin、cos、asin、sqrt、ceil
using namespace std;   // .cpp 裡可以寫，後面就不用一直寫 std::

// 這個檔案自己用的小工具：兩個座標的直線距離（公里），用 haversine 公式（教學 03）。
// 前面加 static：只有這個 .cpp 看得到。
static double distanceKm(double lat1, double lon1, double lat2, double lon2) {
    const double R = 6371.0;                         // 地球半徑，公里
    const double PI = 3.14159265358979;              // 圓周率
    const double toRad = PI / 180.0;                 // 角度 × toRad = 弧度（sin、cos 要用弧度）
    double dLat = (lat2 - lat1) * toRad;             // 緯度差，換成弧度
    double dLon = (lon2 - lon1) * toRad;             // 經度差，換成弧度
    double a = sin(dLat / 2) * sin(dLat / 2) +       // haversine 公式的前半
               cos(lat1 * toRad) * cos(lat2 * toRad) * sin(dLon / 2) * sin(dLon / 2);   // 後半
    return 2 * R * asin(sqrt(a));                    // 換成球面上的距離
}

// 把傳進來的 DataStore 記在 data_，之後的函式要用
FakeTravel::FakeTravel(const DataStore& data) : data_(data) {}

TravelInfo FakeTravel::travel(int fromPlace, int toPlace, int departMin) {
    (void)departMin;                                 // 假的版本不看時間；寫這行是告訴編譯器「我知道沒用到」
    TravelInfo info;                                 // 要回傳的答案
    info.reachable = true;                           // 假的交通：哪裡都到得了
    if (fromPlace == toPlace) {                      // 同一個地點
        info.minutes = 0;                            // 不用時間
        info.fare = 0;                               // 不用錢
        return info;                                 // 直接回傳
    }
    const Place& a = data_.place(fromPlace);         // 出發的地點
    const Place& b = data_.place(toPlace);           // 要去的地點
    double km = distanceKm(a.lat, a.lon, b.lat, b.lon);   // 兩點直線幾公里
    if (km <= 1.0) {                                 // 1 公里內當作走路
        info.minutes = (int)ceil(km * 15);           // 每公里 15 分鐘，無條件進位
        info.fare = 0;                               // 走路不用錢
    } else {                                         // 再遠當作搭車
        info.minutes = (int)ceil(10 + km * 4);       // 等車 10 分鐘＋每公里 4 分鐘，無條件進位
        info.fare = 20;                              // 車資一律 20 元
    }
    return info;                                     // 回傳答案
}

Leg FakeTravel::travelDetail(int fromPlace, int toPlace, int departMin) {
    TravelInfo info = travel(fromPlace, toPlace, departMin);   // 先拿到分鐘和車資
    const Place& a = data_.place(fromPlace);         // 出發的地點
    const Place& b = data_.place(toPlace);           // 要去的地點

    Segment seg;                                     // 整段只有一小段
    if (info.fare == 0) {                            // 不用錢的就是走路（上面 1 公里內的情況）
        seg.mode = "walk";                           // 走路
    } else {                                         // 要錢的是搭車
        seg.mode = "bus";                            // 公車
        seg.lineName = "假的公車";                    // 給畫面看的名字，讓人知道這是測試用的
    }
    seg.departMin = departMin;                       // 這一小段幾點出發
    seg.arriveMin = departMin + info.minutes;        // 幾點到
    seg.fare = info.fare;                            // 車資
    seg.path.push_back(make_pair(a.lat, a.lon));     // 地圖上的線：起點
    seg.path.push_back(make_pair(b.lat, b.lon));     // 終點（中間不轉彎，畫成直線）

    Leg leg;                                         // 整段交通
    leg.segments.push_back(seg);                     // 放進那一小段
    leg.departMin = seg.departMin;                   // 整段幾點出發
    leg.arriveMin = seg.arriveMin;                   // 整段幾點到
    leg.fare = seg.fare;                             // 整段車資
    return leg;                                      // 回傳
}
