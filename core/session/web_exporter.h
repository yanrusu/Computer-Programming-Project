#pragma once
// WebExporter：寫出地圖網頁要用的資料檔。
// 網頁本身是 web/map.html（手寫的，不用 C++ 產生），它會讀這三個資料檔：
//   places.js     所有地點，總覽地圖用
//   trip_data.js  排好的行程，行程表和地圖用
//   routes.js     所有公車路線的形狀，地圖上「公車路線」那一層（預設關掉）
//
// 誰會用它：TripSession 的 exportWeb。

#include <string>
#include "data/data_store.h"
#include "data/types.h"

class WebExporter {
public:
    // 寫出 folder/places.js：所有地點，總覽地圖用
    void writePlaces(const DataStore& data, const std::string& folder) const;

    // 寫出 folder/trip_data.js：排好的行程，行程表和地圖用
    void writeTrip(const Itinerary& it, const DataStore& data, const std::string& folder) const;

    // 寫出 folder/routes.js：讀 csvDir 的 routes.csv、shapes.csv，每條路線一條線。
    // 路線不會變，所以 folder 裡已經有 routes.js 就不重寫
    void writeRoutes(const std::string& csvDir, const std::string& folder) const;
};
