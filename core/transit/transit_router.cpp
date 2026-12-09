#include "transit/transit_router.h"   // 自己的宣告

#include <algorithm>    // lower_bound、reverse
#include <climits>      // INT_MAX：到不了
#include <cmath>        // ceil
#include <cstdio>       // snprintf：把數字排成字串
#include <filesystem>   // create_directories：建快取的資料夾
#include <fstream>      // ifstream、ofstream：讀寫檔
#include <functional>   // greater：讓 priority_queue 變成「小的先出來」
#include <queue>        // priority_queue：Dijkstra 用的優先佇列
#include <sstream>      // stringstream：把一行字串切開
using namespace std;    // .cpp 裡可以寫，後面就不用一直寫 std::

// 整個 TransitRouter 的想法（教學 10 第 3 節、教學 06）：
//
// 交通圖長這樣（叫做「路線節點圖」）：
// - 每個地點、站牌、YouBike 站是一個點（合稱「點」）。
// - 每條公車路線在它經過的每個站牌上，各有一個「路線點」。
// - 站牌 → 路線點：上車，要等車，等多久看時刻表。
// - 路線點 → 下一站的路線點：坐車，時間固定。
// - 路線點 → 站牌：下車。
// - 點和點之間：走路；YouBike 站和 YouBike 站之間：騎車。距離用 StreetRouter 量。
//
// 找路用改過的 Dijkstra：
// - 課本的 dist[x] 存「最短距離」，這裡存「最早幾點到 x」。
// - 走上車邊的時候，在這條路線的發車時刻（排好的 vector<int>）裡，
//   用 lower_bound 找「到站時間＋轉乘緩衝之後的第一班車」。
// - 到不了的點時間是 INT_MAX，不要拿去加，會溢位。

const double WALK_M_PER_MIN = 75;      // 走路每分鐘 75 公尺
const double BIKE_M_PER_MIN = 250;     // 騎 YouBike 每分鐘 250 公尺
const int WALK_MAX_METERS = 800;       // 沿街道 800 公尺內的點才連步行邊
const int BIKE_MAX_METERS = 3000;      // 沿街道 3 公里內的 YouBike 站才連騎車邊
const int BIKE_RENT_RETURN_MIN = 4;    // 借車＋還車共幾分鐘（待研究）

// ===============================================================
// 這個檔案自己用的小工具（前面加 static：只有這個 .cpp 看得到）
// ===============================================================

// 讀一個 CSV：第一行是欄位名稱，跳過；其他每一行切成一格一格。檔案打不開回傳 false
static bool readCsv(const string& path, vector<vector<string>>& rows) {
    rows.clear();                                    // 先清空
    ifstream file(path);                             // 打開檔案
    if (!file) {                                     // 打不開
        return false;                                // 失敗
    }
    string line;                                     // 每次讀到的一行
    getline(file, line);                             // 第一行是欄位名稱，讀掉不要
    while (getline(file, line)) {                    // 一行一行讀
        if (!line.empty() && line.back() == '\r') {  // 有些程式（例如試算表匯出）存的 CSV，行尾會多一個 '\r'
            line.pop_back();                         // 去掉
        }
        if (line.empty()) {                          // 空行
            continue;                                // 跳過
        }
        vector<string> cells;                        // 這一行切好的格子
        stringstream ss(line);                       // 把這一行變成可以一段一段讀的東西
        string cell;                                 // 暫存一格
        while (getline(ss, cell, ',')) {             // 讀到逗號就停
            cells.push_back(cell);                   // 存起來
        }
        rows.push_back(cells);                       // 這一行存起來
    }
    return true;                                     // 讀完了
}

// 「09:30」→ 570（從 0:00 起算的分鐘）；「24:30」→ 1470
static int toMinutes(const string& text) {
    size_t colon = text.find(':');                   // 冒號在哪
    int hour = stoi(text.substr(0, colon));          // 冒號前面是小時
    int minute = stoi(text.substr(colon + 1));       // 冒號後面是分鐘
    return hour * 60 + minute;                       // 換成分鐘
}

// 兩個座標距離的平方（只用來比大小，不用開根號）
static double squaredMeters(double lat1, double lon1, double lat2, double lon2) {
    double dy = (lat1 - lat2) * 111000;              // 緯度差換成公尺：緯度 1 度大約 111 公里
    double dx = (lon1 - lon2) * 101000;              // 經度差換成公尺：在台中，經度 1 度大約 101 公里
    return dx * dx + dy * dy;                        // 距離的平方
}

// ===============================================================
// 建圖
// ===============================================================
bool TransitRouter::build(const DataStore& data, const StreetRouter& street,
                          const CostCalculator& cost, const string& csvDir) {
    data_ = &data;                                   // 記住 DataStore，查地點用
    street_ = &street;                               // 記住 StreetRouter，量距離、畫線用
    cost_ = &cost;                                   // 記住 CostCalculator，算車資用
    stopName_.clear(); stopLat_.clear(); stopLon_.clear();    // 如果之前 build 過，先清掉
    bikeName_.clear(); bikeLat_.clear(); bikeLon_.clear();    // 同上
    routeName_.clear(); routeEstimated_.clear();              // 同上
    cache_.clear();                                  // 記住的車程也清掉

    vector<vector<string>> rows;                     // 讀 CSV 用

    // ---------- 1. 公車站牌：stops.csv（id,name,lat,lon）----------
    if (!readCsv(csvDir + "/stops.csv", rows)) {     // 讀不到
        return false;                                // 失敗
    }
    map<string, int> stopIndex;                      // CSV 的站牌編號（例如 TXG6456）→ 陣列位置
    for (int i = 0; i < (int)rows.size(); i++) {     // 每一行
        if (rows[i].size() < 4) {                    // 格子不夠
            continue;                                // 跳過
        }
        stopIndex[rows[i][0]] = (int)stopName_.size();   // 這個站牌是第幾個
        stopName_.push_back(rows[i][1]);             // 名稱
        stopLat_.push_back(stod(rows[i][2]));        // 緯度
        stopLon_.push_back(stod(rows[i][3]));        // 經度
    }

    // ---------- 2. YouBike 站：bike_stations.csv（沒有這個檔就當作沒有 YouBike）----------
    if (readCsv(csvDir + "/bike_stations.csv", rows)) {   // 讀得到才處理
        for (int i = 0; i < (int)rows.size(); i++) { // 每一行
            if (rows[i].size() < 4) {                // 格子不夠
                continue;                            // 跳過
            }
            bikeName_.push_back(rows[i][1]);         // 名稱
            bikeLat_.push_back(stod(rows[i][2]));    // 緯度
            bikeLon_.push_back(stod(rows[i][3]));    // 經度
        }
    }

    // ---------- 3. 路線：routes.csv（id,name,estimated）----------
    if (!readCsv(csvDir + "/routes.csv", rows)) {    // 讀不到
        return false;                                // 失敗
    }
    map<string, int> routeIndex;                     // CSV 的路線編號（例如 300_0）→ 陣列位置
    for (int i = 0; i < (int)rows.size(); i++) {     // 每一行
        if (rows[i].size() < 2) {                    // 格子不夠
            continue;                                // 跳過
        }
        routeIndex[rows[i][0]] = (int)routeName_.size();   // 這條路線是第幾條
        routeName_.push_back(rows[i][1]);            // 名稱
        routeEstimated_.push_back(rows[i].size() >= 3 && rows[i][2] == "1");   // 班次是不是估計的
    }
    int routeCount = (int)routeName_.size();         // 總共幾條路線（每個方向算一條）
    routeStops_.assign(routeCount, vector<int>());   // 每條路線先準備空的
    routeOffset_.assign(routeCount, vector<int>());  // 同上
    weekdayDep_.assign(routeCount, vector<int>());   // 同上
    holidayDep_.assign(routeCount, vector<int>());   // 同上
    routeShape_.assign(routeCount, vector<pair<double, double>>());   // 同上

    // ---------- 4. 路線依序經過的站：route_stops.csv（route_id,seq,stop_id,offset）----------
    if (!readCsv(csvDir + "/route_stops.csv", rows)) {   // 讀不到
        return false;                                // 失敗
    }
    for (int i = 0; i < (int)rows.size(); i++) {     // 每一行
        if (rows[i].size() < 4) {                    // 格子不夠
            continue;                                // 跳過
        }
        map<string, int>::iterator r = routeIndex.find(rows[i][0]);   // 哪條路線
        map<string, int>::iterator s = stopIndex.find(rows[i][2]);    // 哪個站牌
        if (r == routeIndex.end() || s == stopIndex.end()) {   // 路線或站牌不存在
            return false;                            // 資料有問題
        }
        int seq = stoi(rows[i][1]);                  // 第幾站（從 0 開始）
        if (seq != (int)routeStops_[r->second].size()) {   // 轉換程式會照站序寫，所以應該剛好接在後面
            return false;                            // 順序不對，資料有問題
        }
        routeStops_[r->second].push_back(s->second); // 第 seq 站是這個站牌
        routeOffset_[r->second].push_back(stoi(rows[i][3]));   // 第一站發車後幾分鐘到這站
    }

    // ---------- 5. 發車時間：departures.csv（route_id,day_type,time）----------
    if (!readCsv(csvDir + "/departures.csv", rows)) {    // 讀不到
        return false;                                // 失敗
    }
    for (int i = 0; i < (int)rows.size(); i++) {     // 每一行
        if (rows[i].size() < 3) {                    // 格子不夠
            continue;                                // 跳過
        }
        map<string, int>::iterator r = routeIndex.find(rows[i][0]);   // 哪條路線
        if (r == routeIndex.end()) {                 // 路線不存在
            return false;                            // 資料有問題
        }
        int t = toMinutes(rows[i][2]);               // 發車時間換成分鐘
        if (rows[i][1] == "holiday") {               // 假日的班次
            holidayDep_[r->second].push_back(t);     // 放進假日
        } else {                                     // 平日的班次
            weekdayDep_[r->second].push_back(t);     // 放進平日
        }
    }
    for (int r = 0; r < routeCount; r++) {           // 每條路線
        sort(weekdayDep_[r].begin(), weekdayDep_[r].end());   // 排好序，等一下才能二分搜尋
        sort(holidayDep_[r].begin(), holidayDep_[r].end());   // 同上
    }

    // ---------- 6. 路線形狀：shapes.csv（沒有這個檔也可以，地圖就用站牌連線）----------
    if (readCsv(csvDir + "/shapes.csv", rows)) {     // 讀得到才處理
        for (int i = 0; i < (int)rows.size(); i++) { // 每一行（轉換程式照 seq 順序寫）
            if (rows[i].size() < 4) {                // 格子不夠
                continue;                            // 跳過
            }
            map<string, int>::iterator r = routeIndex.find(rows[i][0]);   // 哪條路線
            if (r != routeIndex.end()) {             // 有這條路線才收
                routeShape_[r->second].push_back(make_pair(stod(rows[i][2]), stod(rows[i][3])));   // 一個點
            }
        }
    }

    // ---------- 7. 點和路線點的編號 ----------
    placeCount_ = (int)data.places().size();         // 地點有幾個
    stopCount_ = (int)stopName_.size();              // 站牌有幾個
    bikeCount_ = (int)bikeName_.size();              // YouBike 站有幾個
    int nodeCount = placeCount_ + stopCount_ + bikeCount_;   // 前面是「點」
    routeNodeStart_.assign(routeCount, 0);           // 每條路線的第一個路線點
    for (int r = 0; r < routeCount; r++) {           // 每條路線
        routeNodeStart_[r] = nodeCount;              // 從這裡開始編
        nodeCount += (int)routeStops_[r].size();     // 這條路線有幾站，就有幾個路線點
    }
    adj_.assign(nodeCount, vector<Edge>());          // 每個點先準備空的邊

    // ---------- 8. 公車的邊：上車、坐車、下車 ----------
    for (int r = 0; r < routeCount; r++) {           // 每條路線
        int stopsOnRoute = (int)routeStops_[r].size();   // 這條路線幾站
        for (int k = 0; k < stopsOnRoute; k++) {     // 每一站
            int routeNode = routeNodeStart_[r] + k;  // 這條路線第 k 站的路線點
            int stopNode = placeCount_ + routeStops_[r][k];   // 這一站的站牌點
            if (k + 1 < stopsOnRoute) {              // 最後一站不用上車、也沒有下一站
                Edge board;                          // 上車邊：站牌 → 路線點
                board.to = routeNode;                // 走到路線點
                board.type = Edge::Board;            // 上車
                board.route = r;                     // 哪條路線（查發車時間用）
                board.seq = k;                       // 第幾站上車（查 offset 用）
                addEdge(stopNode, board);            // 加進去
                Edge ride;                           // 坐車邊：這站 → 下一站
                ride.to = routeNode + 1;             // 下一站的路線點
                ride.type = Edge::Ride;              // 坐車
                ride.minutes = routeOffset_[r][k + 1] - routeOffset_[r][k];   // 兩站之間幾分鐘
                addEdge(routeNode, ride);            // 加進去
            }
            if (k > 0) {                             // 第一站不用下車
                Edge alight;                         // 下車邊：路線點 → 站牌
                alight.to = stopNode;                // 回到站牌點
                alight.type = Edge::Alight;          // 下車，不花時間
                addEdge(routeNode, alight);          // 加進去
            }
        }
    }

    // ---------- 9. 走路、YouBike 的邊（有快取檔就直接讀）----------
    return buildStreetEdges(csvDir + "/../cache/street_edges_cache.csv");
}

void TransitRouter::addEdge(int from, const Edge& e) {
    adj_[from].push_back(e);                         // 從 from 出去多一條邊
}

bool TransitRouter::buildStreetEdges(const string& cacheFile) {
    int pointCount = placeCount_ + stopCount_ + bikeCount_;   // 點的總數

    // 這份資料的「簽名」：點的數量和座標加總。地點、站牌改了，簽名就不一樣，快取就不能用
    double coordSum = 0;                             // 座標加總
    for (int p = 0; p < pointCount; p++) {           // 每個點
        coordSum += pointLat(p) + pointLon(p);       // 加上它的緯度和經度
    }
    char text[120];                                  // 暫存排好的字串
    snprintf(text, sizeof(text), "signature,%d,%d,%d,%.6f",
             placeCount_, stopCount_, bikeCount_, coordSum);   // 例如 signature,60,3608,1857,...
    string signature = text;                         // 換成 string

    // ---------- 有快取、而且簽名一樣：直接讀 ----------
    ifstream in(cacheFile);                          // 試著打開快取檔
    string line;                                     // 每次讀到的一行
    if (in && getline(in, line) && line == signature) {   // 打得開，第一行簽名也對得上
        pointStreetNode_.assign(pointCount, -1);     // 每個點最近的路口
        while (getline(in, line)) {                  // 一行一行讀
            vector<string> cells;                    // 切好的格子
            stringstream ss(line);                   // 準備切
            string cell;                             // 暫存一格
            while (getline(ss, cell, ',')) {         // 用逗號切
                cells.push_back(cell);               // 存起來
            }
            if (cells.size() == 3 && cells[0] == "node") {     // node,點,路口
                pointStreetNode_[stoi(cells[1])] = stoi(cells[2]);   // 這個點最近的路口
            } else if (cells.size() == 5 && cells[0] == "edge") {   // edge,從,到,種類,分鐘
                Edge e;                              // 一條邊
                e.to = stoi(cells[2]);               // 到哪個點
                e.type = (cells[3] == "bike") ? Edge::Bike : Edge::Walk;   // 騎車還是走路
                e.minutes = stoi(cells[4]);          // 幾分鐘
                addEdge(stoi(cells[1]), e);          // 加進去
            }
        }
        return true;                                 // 讀完了
    }

    // ---------- 沒有快取（或資料改過）：用 StreetRouter 算 ----------
    pointStreetNode_.assign(pointCount, -1);         // 每個點最近的路口
    map<int, vector<int>> pointsAt;                  // 路口 → 在這個路口上的點
    for (int p = 0; p < pointCount; p++) {           // 每個點
        int node = street_->nearestNode(pointLat(p), pointLon(p));   // 找最近的路口（太遠的是 -1）
        pointStreetNode_[p] = node;                  // 記下來
        if (node != -1) {                            // 在街道資料的範圍內
            pointsAt[node].push_back(p);             // 這個路口上多了這個點
        }
    }
    if (pointsAt.empty()) {                          // 一個點都吸附不到：街道資料還沒讀
        return false;                                // 沒辦法建步行邊
    }

    for (int p = 0; p < pointCount; p++) {           // 每個點跑一次有上限的 Dijkstra
        if (pointStreetNode_[p] == -1) {             // 在範圍外的點，沒有步行邊
            continue;                                // 跳過
        }
        vector<pair<int, int>> near = street_->reachable(pointStreetNode_[p], WALK_MAX_METERS);   // 800 公尺內的路口
        for (int i = 0; i < (int)near.size(); i++) { // 每個走得到的路口
            map<int, vector<int>>::iterator it = pointsAt.find(near[i].first);   // 這個路口上有沒有點
            if (it == pointsAt.end()) {              // 沒有
                continue;                            // 看下一個
            }
            for (int k = 0; k < (int)it->second.size(); k++) {   // 路口上的每個點
                int q = it->second[k];               // 那個點
                if (q == p) {                        // 自己
                    continue;                        // 跳過
                }
                Edge e;                              // 步行邊 p → q
                e.to = q;                            // 走到 q
                e.type = Edge::Walk;                 // 走路
                e.minutes = (int)ceil(near[i].second / WALK_M_PER_MIN);   // 公尺 ÷ 75，無條件進位
                if (e.minutes < 1) {                 // 兩個點在同一個路口上
                    e.minutes = 1;                   // 至少算 1 分鐘
                }
                addEdge(p, e);                       // 加進去
            }
        }
    }

    int firstBike = placeCount_ + stopCount_;        // 第一個 YouBike 站的點編號
    for (int p = firstBike; p < pointCount; p++) {   // 每個 YouBike 站
        if (pointStreetNode_[p] == -1) {             // 在範圍外的站，沒有騎車邊
            continue;                                // 跳過
        }
        vector<pair<int, int>> near = street_->reachable(pointStreetNode_[p], BIKE_MAX_METERS);   // 3 公里內的路口
        for (int i = 0; i < (int)near.size(); i++) { // 每個騎得到的路口
            map<int, vector<int>>::iterator it = pointsAt.find(near[i].first);   // 這個路口上有沒有點
            if (it == pointsAt.end()) {              // 沒有
                continue;                            // 看下一個
            }
            for (int k = 0; k < (int)it->second.size(); k++) {   // 路口上的每個點
                int q = it->second[k];               // 那個點
                if (q == p || q < firstBike) {       // 自己，或不是 YouBike 站（不能隨便還車）
                    continue;                        // 跳過
                }
                Edge e;                              // 騎車邊 p → q
                e.to = q;                            // 騎到 q
                e.type = Edge::Bike;                 // 騎 YouBike
                e.minutes = (int)ceil(near[i].second / BIKE_M_PER_MIN) + BIKE_RENT_RETURN_MIN;   // 騎車＋借還車
                addEdge(p, e);                       // 加進去
            }
        }
    }

    // ---------- 存快取：下次開程式直接讀 ----------
    filesystem::path folder = filesystem::path(cacheFile).parent_path();   // 快取檔所在的資料夾
    error_code ignored;                              // 建資料夾失敗也不要讓程式停下來
    filesystem::create_directories(folder, ignored); // 資料夾不存在就建
    ofstream out(cacheFile);                         // 打開要寫的檔案
    if (out) {                                       // 打得開才寫（寫不了就算了，下次再算一次）
        out << signature << "\n";                    // 第一行：簽名
        for (int p = 0; p < pointCount; p++) {       // 每個點最近的路口
            out << "node," << p << "," << pointStreetNode_[p] << "\n";
        }
        for (int p = 0; p < pointCount; p++) {       // 每個點出去的步行邊、騎車邊
            for (int k = 0; k < (int)adj_[p].size(); k++) {   // 每條邊
                const Edge& e = adj_[p][k];          // 這條邊
                if (e.type == Edge::Walk || e.type == Edge::Bike) {   // 只存走路和騎車（公車的邊每次從 CSV 建）
                    out << "edge," << p << "," << e.to << "," << (e.type == Edge::Bike ? "bike" : "walk")
                        << "," << e.minutes << "\n";
                }
            }
        }
    }
    return true;                                     // 建好了
}

// ===============================================================
// 設定
// ===============================================================
void TransitRouter::setDay(int weekday, bool isHoliday) {
    holiday_ = isHoliday || weekday == 0 || weekday == 6;   // 國定假日、星期日、星期六用假日班表
    clearCache();                                    // 換了日子，算過的車程就不準了
}

void TransitRouter::setOptions(const TripRequest& req, const Settings& s) {
    allowBus_ = req.allowBus;                        // 可以搭公車嗎
    allowBike_ = req.allowBike;                      // 可以騎 YouBike 嗎
    transferBuffer_ = s.transferBuffer;              // 上車前多留幾分鐘
    slotMin_ = (s.slotMin > 0) ? s.slotMin : 1;      // 時段長度，至少 1 分鐘（不能除以 0）
    clearCache();                                    // 改了之後，算過的車程就不準了
}

void TransitRouter::clearCache() {
    cache_.clear();                                  // 把記住的車程全部清掉
}

// ===============================================================
// 看時刻的 Dijkstra
// ===============================================================

// 在 t 這個時間走上邊 e，幾點會到另一頭；走不了回傳 INT_MAX
int TransitRouter::edgeArrive(const Edge& e, int t) const {
    if (e.type == Edge::Walk || e.type == Edge::Ride) {   // 走路、坐車：固定幾分鐘
        return t + e.minutes;
    }
    if (e.type == Edge::Alight) {                    // 下車：不花時間
        return t;
    }
    if (e.type == Edge::Bike) {                      // 騎 YouBike
        if (!allowBike_) {                           // 使用者沒勾 YouBike
            return INT_MAX;                          // 這條邊不能走
        }
        return t + e.minutes;
    }
    // 剩下的是上車：要等車
    if (!allowBus_) {                                // 使用者沒勾公車
        return INT_MAX;                              // 這條邊不能走
    }
    const vector<int>& deps = holiday_ ? holidayDep_[e.route] : weekdayDep_[e.route];   // 這條路線第一站的發車時間
    int offset = routeOffset_[e.route][e.seq];       // 第一站發車後幾分鐘到這站
    int earliest = t + transferBuffer_ - offset;     // 第一站至少要這個時間發車，車到這站時才 ≥ 現在＋緩衝
    vector<int>::const_iterator it = lower_bound(deps.begin(), deps.end(), earliest);   // 二分搜尋：第一班 ≥ earliest
    if (it == deps.end()) {                          // 今天沒車了
        return INT_MAX;
    }
    return *it + offset;                             // 那班車到這站的時間 = 上車時間
}

void TransitRouter::runDijkstra(int fromPlace, int departMin, int stopNode,
                                vector<int>& arrive, vector<int>& prevNode,
                                vector<int>& prevEdge) const {
    int nodeCount = (int)adj_.size();                // 點的總數
    arrive.assign(nodeCount, INT_MAX);               // 一開始每個點都到不了
    prevNode.assign(nodeCount, -1);                  // 走到這個點之前在哪個點
    prevEdge.assign(nodeCount, -1);                  // 從那個點走的是第幾條邊
    priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> pq;   // （幾點到, 點），早的先出來

    arrive[fromPlace] = departMin;                   // 起點：出發時間就在這裡
    pq.push(make_pair(departMin, fromPlace));        // 從起點開始

    while (!pq.empty()) {                            // 還有點等著處理
        int t = pq.top().first;                      // 拿出最早到的：幾點到
        int u = pq.top().second;                     // 哪個點
        pq.pop();                                    // 從 queue 拿掉
        if (t > arrive[u]) {                         // 過期的紀錄
            continue;                                // 跳過
        }
        if (u == stopNode) {                         // 拿出要找的終點了
            break;                                   // 它的時間已經確定，提早結束
        }
        for (int k = 0; k < (int)adj_[u].size(); k++) {   // 從 u 出去的每條邊
            const Edge& e = adj_[u][k];              // 這條邊
            int t2 = edgeArrive(e, t);               // 走這條邊幾點到另一頭
            if (t2 < arrive[e.to]) {                 // 比目前知道的還早（INT_MAX 不會進來）
                arrive[e.to] = t2;                   // 更新
                prevNode[e.to] = u;                  // 記下從哪個點來
                prevEdge[e.to] = k;                  // 記下走哪條邊
                pq.push(make_pair(t2, e.to));        // 放進 queue
            }
        }
    }
}

// 從 target 沿著 prev 倒推回起點，每一段搭乘問 CostCalculator 多少錢
int TransitRouter::pathFare(int target, const vector<int>& prevNode,
                            const vector<int>& prevEdge) const {
    int fare = 0;                                    // 車資加總
    int alightStop = -1;                             // 倒著走，會先遇到下車站
    int node = target;                               // 從終點開始
    while (prevNode[node] != -1) {                   // 還沒回到起點
        int u = prevNode[node];                      // 前一個點
        const Edge& e = adj_[u][prevEdge[node]];     // 從 u 走到 node 的那條邊
        if (e.type == Edge::Alight) {                // 下車邊：node 是下車的站牌
            alightStop = node - placeCount_;         // 換成站牌編號（0 ~ S-1）
        } else if (e.type == Edge::Board) {          // 上車邊：u 是上車的站牌
            fare += cost_->rideFare(e.route, u - placeCount_, alightStop);   // 這一段搭乘多少錢
        }
        node = u;                                    // 往前一個點
    }
    return fare;                                     // 回傳
}

// ===============================================================
// 對外的兩個函式
// ===============================================================
TravelInfo TransitRouter::travel(int fromPlace, int toPlace, int departMin) {
    TravelInfo info;                                 // 要回傳的答案，reachable 一開始是 false
    if (fromPlace < 0 || fromPlace >= placeCount_ || toPlace < 0 || toPlace >= placeCount_) {   // 編號不合法
        return info;                                 // 到不了
    }
    if (fromPlace == toPlace) {                      // 同一個地點
        info.reachable = true;                       // 到得了
        return info;                                 // 0 分鐘、0 元
    }

    int slot = (departMin + slotMin_ - 1) / slotMin_ * slotMin_;   // 出發時間往後對齊，例如 9:03 → 9:10
    pair<int, int> key = make_pair(fromPlace, slot); // 記車程用的鑰匙
    map<pair<int, int>, vector<TravelInfo>>::iterator it = cache_.find(key);   // 算過了嗎
    if (it == cache_.end()) {                        // 還沒算過：跑一次 Dijkstra，到所有地點的結果一起記住
        vector<int> arrive, prevNode, prevEdge;      // Dijkstra 的結果
        runDijkstra(fromPlace, slot, -1, arrive, prevNode, prevEdge);   // -1：不用提早停
        vector<TravelInfo> all(placeCount_);         // 到每個地點的結果
        for (int p = 0; p < placeCount_; p++) {      // 每個地點
            if (arrive[p] != INT_MAX) {              // 到得了
                all[p].reachable = true;             // 記下來
                all[p].minutes = arrive[p] - slot;   // 從對齊的時間算要幾分鐘
                all[p].fare = pathFare(p, prevNode, prevEdge);   // 車資
            }
        }
        it = cache_.insert(make_pair(key, all)).first;   // 記住，it 指到剛放進去的那筆
    }

    info = it->second[toPlace];                      // 拿出到 toPlace 的結果
    if (info.reachable) {                            // 到得了的話
        info.minutes += slot - departMin;            // 從真正的出發時間算：等到對齊時間的那幾分鐘也算進去
    }
    return info;                                     // 回傳
}

Leg TransitRouter::travelDetail(int fromPlace, int toPlace, int departMin) {
    Leg leg;                                         // 要回傳的整段交通
    leg.departMin = departMin;                       // 幾點出發
    leg.arriveMin = departMin;                       // 先當作馬上到（同一個地點就是這樣）
    if (fromPlace < 0 || fromPlace >= placeCount_ || toPlace < 0 || toPlace >= placeCount_) {   // 編號不合法
        leg.arriveMin = -1;                          // -1 表示到不了
        return leg;
    }
    if (fromPlace == toPlace) {                      // 同一個地點
        return leg;                                  // 不用移動
    }

    vector<int> arrive, prevNode, prevEdge;          // Dijkstra 的結果
    runDijkstra(fromPlace, departMin, toPlace, arrive, prevNode, prevEdge);   // 用精確的出發時間，拿出終點就停
    if (arrive[toPlace] == INT_MAX) {                // 到不了
        leg.arriveMin = -1;                          // -1 表示到不了
        return leg;
    }

    // 倒推：從終點沿著 prev 走回起點，記下每一步（從哪個點、走第幾條邊）
    vector<int> stepFrom;                            // 每一步從哪個點出發
    vector<int> stepEdge;                            // 每一步走那個點的第幾條邊
    int node = toPlace;                              // 從終點開始
    while (node != fromPlace) {                      // 還沒回到起點
        stepFrom.push_back(prevNode[node]);          // 前一個點
        stepEdge.push_back(prevEdge[node]);          // 走的邊
        node = prevNode[node];                       // 往前
    }
    reverse(stepFrom.begin(), stepFrom.end());       // 倒推出來是反的，轉成「起點 → 終點」
    reverse(stepEdge.begin(), stepEdge.end());       // 同上

    // 把一步一步合成一小段一小段（Segment）
    int n = (int)stepFrom.size();                    // 總共幾步
    int i = 0;                                       // 現在看到第幾步
    while (i < n) {                                  // 還有步沒處理
        int u = stepFrom[i];                         // 這一步從哪個點出發
        const Edge& e = adj_[u][stepEdge[i]];        // 這一步走的邊
        Segment seg;                                 // 新的一小段

        if (e.type == Edge::Walk) {                  // ■ 走路：連續的走路邊合成一段
            seg.mode = "walk";                       // 走路
            seg.departMin = arrive[u];               // 幾點開始走
            seg.fromName = pointName(u);             // 從哪裡
            seg.fromStop = (u >= placeCount_ && u < placeCount_ + stopCount_) ? u - placeCount_ : -1;   // 是站牌的話記下來
            int last = u;                            // 走到的最後一個點
            while (i < n && adj_[stepFrom[i]][stepEdge[i]].type == Edge::Walk) {   // 下一步也是走路
                int to = adj_[stepFrom[i]][stepEdge[i]].to;   // 走到哪
                vector<pair<double, double>> part = walkPath(stepFrom[i], to);   // 這一步沿街道的線
                for (int k = 0; k < (int)part.size(); k++) {   // 接到後面
                    seg.path.push_back(part[k]);
                }
                last = to;                           // 現在走到這裡
                i++;                                 // 下一步
            }
            seg.arriveMin = arrive[last];            // 走到的時間
            seg.toName = pointName(last);            // 走到哪裡
            seg.toStop = (last >= placeCount_ && last < placeCount_ + stopCount_) ? last - placeCount_ : -1;   // 是站牌的話記下來
        } else if (e.type == Edge::Bike) {           // ■ 騎 YouBike：連續的騎車邊合成一段
            // 一條騎車邊最遠 3 公里，比較遠的會接好幾條（中途還車再借）。
            // 給人看時合成一段，時間照算（每條都含借還車時間，所以會稍微估長一點）
            seg.mode = "bike";                       // 騎車
            seg.lineName = "YouBike";                // 給人看的名稱
            seg.departMin = arrive[u];               // 幾點借車
            seg.fromName = pointName(u);             // 從哪個 YouBike 站
            int last = u;                            // 騎到的最後一個站
            while (i < n && adj_[stepFrom[i]][stepEdge[i]].type == Edge::Bike) {   // 下一步也是騎車
                int to = adj_[stepFrom[i]][stepEdge[i]].to;   // 騎到哪
                vector<pair<double, double>> part = walkPath(stepFrom[i], to);   // 這一步沿街道的線
                for (int k = 0; k < (int)part.size(); k++) {   // 接到後面
                    seg.path.push_back(part[k]);
                }
                last = to;                           // 現在騎到這裡
                i++;                                 // 下一步
            }
            seg.arriveMin = arrive[last];            // 幾點還車
            seg.toName = pointName(last);            // 到哪個 YouBike 站
        } else if (e.type == Edge::Board) {          // ■ 搭公車：上車 → 坐車好幾站 → 下車
            int r = e.route;                         // 哪條路線
            int k1 = e.seq;                          // 第幾站上車
            int j = i + 1;                           // 上車後的下一步
            while (j < n && adj_[stepFrom[j]][stepEdge[j]].type == Edge::Ride) {   // 一直坐車
                j++;                                 // 再下一步
            }
            if (j >= n) {                            // 沒有下車就結束了（不會發生：終點一定是地點）
                break;                               // 保險起見，不要讀到陣列外面
            }
            int alightNode = stepFrom[j];            // 第 j 步是下車：從這個路線點下車
            int k2 = alightNode - routeNodeStart_[r];   // 第幾站下車
            int boardStop = u - placeCount_;         // 上車站牌
            int alightStop = routeStops_[r][k2];     // 下車站牌
            seg.mode = "bus";                        // 公車
            seg.lineId = r;                          // 路線編號（查票價用）
            seg.lineName = routeName_[r];            // 路線名稱
            if (routeEstimated_[r]) {                // 班次是估計的
                seg.lineName += "（班次估計）";       // 讓使用者知道
            }
            seg.fromStop = boardStop;                // 上車站
            seg.toStop = alightStop;                 // 下車站
            seg.fromName = stopName_[boardStop];     // 上車站名稱
            seg.toName = stopName_[alightStop];      // 下車站名稱
            seg.departMin = arrive[e.to];            // 上車時間（車到這站的時間）
            seg.arriveMin = arrive[alightNode];      // 到下車站的時間
            seg.fare = cost_->rideFare(r, boardStop, alightStop);   // 這一段多少錢
            seg.path = busPath(r, k1, k2);           // 地圖上的線
            i = j + 1;                               // 跳過下車那一步
        } else {                                     // 不會發生（坐車、下車邊都在上面處理掉了）
            i++;                                     // 保險起見，往下一步
            continue;                                // 不加這一段
        }
        leg.fare += seg.fare;                        // 整段車資
        leg.segments.push_back(seg);                 // 加進去
    }
    leg.arriveMin = arrive[toPlace];                 // 整段幾點到
    return leg;                                      // 回傳
}

// ===============================================================
// 點的資料、地圖上的線
// ===============================================================
double TransitRouter::pointLat(int p) const {
    if (p < placeCount_) {                           // 地點
        return data_->place(p).lat;
    }
    if (p < placeCount_ + stopCount_) {              // 站牌
        return stopLat_[p - placeCount_];
    }
    return bikeLat_[p - placeCount_ - stopCount_];   // YouBike 站
}

double TransitRouter::pointLon(int p) const {
    if (p < placeCount_) {                           // 地點
        return data_->place(p).lon;
    }
    if (p < placeCount_ + stopCount_) {              // 站牌
        return stopLon_[p - placeCount_];
    }
    return bikeLon_[p - placeCount_ - stopCount_];   // YouBike 站
}

string TransitRouter::pointName(int p) const {
    if (p < placeCount_) {                           // 地點
        return data_->place(p).name;
    }
    if (p < placeCount_ + stopCount_) {              // 站牌
        return stopName_[p - placeCount_];
    }
    return bikeName_[p - placeCount_ - stopCount_];  // YouBike 站
}

// 兩個點之間沿街道的線：起點 → 沿路的路口 → 終點
vector<pair<double, double>> TransitRouter::walkPath(int from, int to) const {
    vector<pair<double, double>> points;             // 要回傳的線
    points.push_back(make_pair(pointLat(from), pointLon(from)));   // 起點本身
    vector<pair<double, double>> street = street_->path(pointStreetNode_[from], pointStreetNode_[to]);   // 中間沿街道（範圍外是空的，就畫直線）
    for (int k = 0; k < (int)street.size(); k++) {   // 接上去
        points.push_back(street[k]);
    }
    points.push_back(make_pair(pointLat(to), pointLon(to)));   // 終點本身
    return points;                                   // 回傳
}

// 搭車段的線：從路線形狀切出「上車站到下車站」那一截；沒有形狀就用站牌連線
vector<pair<double, double>> TransitRouter::busPath(int route, int k1, int k2) const {
    const vector<pair<double, double>>& shape = routeShape_[route];   // 這條路線的形狀
    int boardStop = routeStops_[route][k1];          // 上車站
    int alightStop = routeStops_[route][k2];         // 下車站
    if (shape.size() >= 2) {                         // 有形狀
        int i1 = 0;                                  // 形狀上離上車站最近的點
        for (int i = 1; i < (int)shape.size(); i++) {    // 每個點比一次
            if (squaredMeters(shape[i].first, shape[i].second, stopLat_[boardStop], stopLon_[boardStop]) <
                squaredMeters(shape[i1].first, shape[i1].second, stopLat_[boardStop], stopLon_[boardStop])) {
                i1 = i;                              // 比較近，換成它
            }
        }
        int i2 = i1;                                 // 離下車站最近的點，要在上車站後面
        for (int i = i1 + 1; i < (int)shape.size(); i++) {   // 從上車站往後找
            if (squaredMeters(shape[i].first, shape[i].second, stopLat_[alightStop], stopLon_[alightStop]) <
                squaredMeters(shape[i2].first, shape[i2].second, stopLat_[alightStop], stopLon_[alightStop])) {
                i2 = i;                              // 比較近，換成它
            }
        }
        if (i2 > i1) {                               // 切得出一截
            vector<pair<double, double>> part(shape.begin() + i1, shape.begin() + i2 + 1);   // 第 i1 到 i2 個點
            return part;                             // 回傳
        }
    }
    vector<pair<double, double>> points;             // 沒有形狀：用經過的站牌連線
    for (int k = k1; k <= k2; k++) {                 // 上車站到下車站
        int s = routeStops_[route][k];               // 第 k 站
        points.push_back(make_pair(stopLat_[s], stopLon_[s]));   // 站牌座標
    }
    return points;                                   // 回傳
}
