#include "session/web_exporter.h"

#include <cstdio>      // snprintf：把小數寫成固定位數
#include <fstream>     // ifstream、ofstream
#include <map>         // map：路線編號 → 名稱
#include <sstream>     // stringstream：切一行
#include <vector>
using namespace std;

// 為什麼是 .js 不是 .json：瀏覽器直接打開電腦裡的網頁（file://）時讀不到 .json，
// 但用 <script src="places.js"> 載得到 .js。
// 所以檔案內容就是一個 JavaScript 變數，例如：
//     const PLACES = [
//       {"name": "台中州廳", "lat": 24.1385, "lon": 120.6766, ...},
//       ...
//     ];
// 用 ofstream 一行一行寫出去就好（教學 08 第 4 節）。

// ===============================================================
// 這個檔案自己用的小工具
// ===============================================================

// 字串加上雙引號。名字裡如果有 " 或 \ 要在前面多加一個 \，不然網頁會壞掉
static string quote(const string& text) {
    string out = "\"";
    for (char ch : text) {
        if (ch == '"' || ch == '\\') {
            out += '\\';
        }
        out += ch;
    }
    return out + "\"";
}

// 分鐘 → "09:30"（過午夜的 25:00 寫成 01:00）
static string hm(int minutes) {
    if (minutes < 0) {
        return "";
    }
    char text[16];
    snprintf(text, sizeof(text), "%02d:%02d", (minutes / 60) % 24, minutes % 60);
    return text;
}

// 座標寫成小數點後 5 位（大約 1 公尺），檔案才不會太大
static string coord(double lat, double lon) {
    char text[48];
    snprintf(text, sizeof(text), "[%.5f,%.5f]", lat, lon);
    return text;
}

// 一行用逗號切開
static vector<string> split(const string& line) {
    vector<string> cells;
    string cell;
    stringstream ss(line);
    while (getline(ss, cell, ',')) {
        cells.push_back(cell);
    }
    return cells;
}

// ===============================================================
// places.js
// ===============================================================
void WebExporter::writePlaces(const DataStore& data, const string& folder) const {
    ofstream out(folder + "/places.js");
    out << "// 程式產生的檔案（WebExporter::writePlaces），不要手改\n";
    out << "const PLACES = [\n";
    for (const Place& p : data.places()) {
        out << "  {\"id\": " << p.id << ", \"name\": " << quote(p.name)
            << ", \"pos\": " << coord(p.lat, p.lon)
            << ", \"spot\": " << (p.isSpot ? "true" : "false");
        out << ", \"cats\": [";                      // 是哪幾類（0～6），地圖依第一類上色
        bool first = true;
        for (int k = 0; k < 7; k++) {
            if (p.category[k]) {
                out << (first ? "" : ",") << k;
                first = false;
            }
        }
        out << "], \"hours\": [";                    // 星期日～六的開放時間，公休是 ""
        for (int d = 0; d < 7; d++) {
            string h = p.openMin[d] < 0 ? "" : hm(p.openMin[d]) + "-" + hm(p.closeMin[d]);
            out << (d ? "," : "") << quote(h);
        }
        out << "], \"stay\": " << p.stayMin << ", \"ticket\": " << p.ticket
            << ", \"rating\": " << p.rating << "},\n";
    }
    out << "];\n";
}

// ===============================================================
// trip_data.js
// ===============================================================
void WebExporter::writeTrip(const Itinerary& it, const DataStore& data, const string& folder) const {
    ofstream out(folder + "/trip_data.js");
    out << "// 程式產生的檔案（WebExporter::writeTrip），不要手改\n";
    out << "const TRIP = {\n";

    // 1. 每一站。吃飯站沒有地點，座標用前一站的（在上一站附近吃）
    out << "  \"stops\": [\n";
    double lastLat = 0, lastLon = 0;
    for (const ItineraryStop& stop : it.stops) {
        string kind, name;
        if (stop.kind == ItineraryStop::Meal) {
            kind = "meal";
            name = stop.isDinner ? "晚餐" : "午餐";
        } else {
            const Place& p = data.place(stop.placeId);
            name = p.name;
            lastLat = p.lat;
            lastLon = p.lon;
            kind = stop.kind == ItineraryStop::Start ? "start" : stop.kind == ItineraryStop::End ? "end" : "spot";
        }
        out << "    {\"kind\": " << quote(kind) << ", \"name\": " << quote(name)
            << ", \"place\": " << stop.placeId << ", \"pos\": " << coord(lastLat, lastLon)
            << ", \"arrive\": " << quote(hm(stop.arriveMin)) << ", \"start\": " << quote(hm(stop.startMin))
            << ", \"depart\": " << quote(hm(stop.departMin)) << "},\n";
    }
    out << "  ],\n";

    // 2. 每一段交通（legs[i] 是第 i 站到第 i+1 站），每一小段有方式、路線、上下車站、時間、線
    out << "  \"legs\": [\n";
    for (const Leg& leg : it.legs) {
        out << "    {\"depart\": " << quote(hm(leg.departMin)) << ", \"arrive\": " << quote(hm(leg.arriveMin))
            << ", \"fare\": " << leg.fare << ", \"segments\": [\n";
        for (const Segment& seg : leg.segments) {
            out << "      {\"mode\": " << quote(seg.mode) << ", \"line\": " << quote(seg.lineName)
                << ", \"from\": " << quote(seg.fromName) << ", \"to\": " << quote(seg.toName)
                << ", \"depart\": " << quote(hm(seg.departMin)) << ", \"arrive\": " << quote(hm(seg.arriveMin))
                << ", \"fare\": " << seg.fare << ", \"path\": [";
            for (size_t k = 0; k < seg.path.size(); k++) {
                out << (k ? "," : "") << coord(seg.path[k].first, seg.path[k].second);
            }
            out << "]},\n";
        }
        out << "    ]},\n";
    }
    out << "  ],\n";

    // 3. 費用小計和提醒
    out << "  \"fareTotal\": " << it.fareTotal << ", \"ticketTotal\": " << it.ticketTotal
        << ", \"mealTotal\": " << it.mealTotal << ",\n";
    out << "  \"warnings\": [";
    for (size_t k = 0; k < it.warnings.size(); k++) {
        out << (k ? ", " : "") << quote(it.warnings[k]);
    }
    out << "]\n};\n";
}

// ===============================================================
// routes.js
// ===============================================================
void WebExporter::writeRoutes(const string& csvDir, const string& folder) const {
    string file = folder + "/routes.js";
    if (ifstream(file)) {                            // 已經有了：路線不會變，不用重寫
        return;
    }

    // 路線名稱：routes.csv（id,name,estimated）
    map<string, string> names;
    ifstream in(csvDir + "/routes.csv");
    string line;
    getline(in, line);                               // 欄位名稱
    while (getline(in, line)) {
        vector<string> c = split(line);
        if (c.size() >= 2) {
            names[c[0]] = c[1];
        }
    }

    // 形狀：shapes.csv（route_id,seq,lat,lon），同一條路線的點照順序連在一起
    ofstream out(file);
    out << "// 程式產生的檔案（WebExporter::writeRoutes），不要手改\n";
    out << "const ROUTES = [\n";
    ifstream shapes(csvDir + "/shapes.csv");
    getline(shapes, line);                           // 欄位名稱
    string current;                                  // 正在寫哪條路線
    while (getline(shapes, line)) {
        vector<string> c = split(line);
        if (c.size() < 4) {
            continue;
        }
        if (c[0] != current) {                       // 換下一條路線
            if (current != "") {
                out << "]},\n";                      // 上一條收尾
            }
            current = c[0];
            out << "  {\"name\": " << quote(names[current]) << ", \"path\": [";
        } else {
            out << ",";
        }
        out << coord(stod(c[2]), stod(c[3]));
    }
    if (current != "") {
        out << "]},\n";
    }
    out << "];\n";
}
