#include "street/street_router.h"   // 自己的宣告

#include <algorithm>    // reverse：把 vector 前後顛倒
#include <climits>      // INT_MAX：int 能存的最大值，拿來代表「走不到」
#include <fstream>      // ifstream：讀檔
#include <functional>   // greater：讓 priority_queue 變成「小的先出來」
#include <queue>        // priority_queue：Dijkstra 用的優先佇列
#include <sstream>      // stringstream：把一行字串切開
using namespace std;    // .cpp 裡可以寫，後面就不用一直寫 std::

const double MAX_SNAP_METERS = 500;   // 最近的路口超過這麼遠，就當作在街道資料的範圍外

// 整個 StreetRouter 的想法（教學 10 第 2 節、教學 06 第 8 節）：
// - 把街道想成一張圖：每個路口是一個點，每段路是一條邊，邊的長度是公尺。
// - 站牌、景點的座標通常不剛好在路口上，所以先找「離它最近的路口」。
// - 從一個路口跑課本的 Dijkstra，超過距離上限就停，就知道附近每個路口走幾公尺。
// - 它只量公尺。換成分鐘、建邊、存檔都是 TransitRouter 的事。

// 這個檔案自己用的小工具：把一行 CSV 用逗號切成好幾格。
// 前面加 static：只有這個 .cpp 看得到，不會跟別的檔案的同名函式打架。
static vector<string> splitComma(string line) {      // line 用傳值（複製一份），因為等一下要改它
    if (!line.empty() && line.back() == '\r') {      // 有些程式（例如試算表匯出）存的 CSV，每行最後會多一個 '\r'
        line.pop_back();                             // 把它去掉，不然最後一格會多一個看不見的字元
    }
    vector<string> cells;                            // 切好的每一格放這裡
    stringstream ss(line);                           // 把這一行變成可以「一段一段讀」的東西
    string cell;                                     // 暫存每次讀到的一格
    while (getline(ss, cell, ',')) {                 // 讀到逗號就停，讀到的那段放進 cell
        cells.push_back(cell);                       // 存起來
    }
    return cells;                                    // 回傳全部的格子
}

bool StreetRouter::load(const string& csvDir) {
    nodeLat_.clear();                                // 如果之前讀過，先把舊的緯度清掉
    nodeLon_.clear();                                // 舊的經度也清掉
    adj_.clear();                                    // 舊的路段也清掉

    // ---------- 1. 讀路口：street_nodes.csv，欄位是 id,lat,lon ----------
    ifstream nodeFile(csvDir + "/street_nodes.csv"); // 打開路口的檔案
    if (!nodeFile) {                                 // 打不開（路徑錯了、檔案不存在）
        return false;                                // 告訴呼叫的人：讀檔失敗
    }
    string line;                                     // 存每次讀到的一整行
    getline(nodeFile, line);                         // 第一行是欄位名稱，讀掉不要
    while (getline(nodeFile, line)) {                // 一行一行讀，讀到檔案結束為止
        vector<string> cells = splitComma(line);     // 切成 [id, lat, lon]
        if (cells.size() < 3) {                      // 空行，或格子不夠
            continue;                                // 跳過這一行
        }
        int id = stoi(cells[0]);                     // 編號：字串轉成整數
        if (id != (int)nodeLat_.size()) {            // 編號要剛好是 0、1、2…（等於目前讀了幾個）
            return false;                            // 不是的話資料有問題，不要硬讀
        }
        nodeLat_.push_back(stod(cells[1]));          // 緯度：字串轉成小數，存到第 id 格
        nodeLon_.push_back(stod(cells[2]));          // 經度：同上
    }

    int nodeCount = (int)nodeLat_.size();              // 總共有幾個路口
    adj_.resize(nodeCount);                          // 每個路口先準備一個空的鄰居清單

    // ---------- 2. 讀路段：street_edges.csv，欄位是 from,to,meters ----------
    ifstream edgeFile(csvDir + "/street_edges.csv"); // 打開路段的檔案
    if (!edgeFile) {                                 // 打不開
        return false;                                // 讀檔失敗
    }
    getline(edgeFile, line);                         // 第一行是欄位名稱，讀掉不要
    while (getline(edgeFile, line)) {                // 一行一行讀
        vector<string> cells = splitComma(line);     // 切成 [from, to, meters]
        if (cells.size() < 3) {                      // 空行，或格子不夠
            continue;                                // 跳過這一行
        }
        int from = stoi(cells[0]);                   // 路段的一頭
        int to = stoi(cells[1]);                     // 路段的另一頭
        int meters = (int)(stod(cells[2]) + 0.5);    // 長度可能有小數，加 0.5 再取整數 = 四捨五入
        if (from < 0 || from >= nodeCount ||         // 一頭的編號不在 0 ~ nodeCount-1 之間
            to < 0 || to >= nodeCount) {             // 或另一頭不在
            return false;                            // 路段接到不存在的路口，資料有問題
        }
        adj_[from].push_back(make_pair(to, meters)); // from 可以走到 to，走 meters 公尺
        adj_[to].push_back(make_pair(from, meters)); // 路可以雙向走，to 也可以走回 from
    }
    return true;                                     // 兩個檔案都讀完了
}

int StreetRouter::nearestNode(double lat, double lon) const {
    int best = -1;                                   // 目前最近的路口，-1 表示還沒找到
    double bestDist = 0;                             // 目前最近的距離（平方）；best 是 -1 時不會用到
    for (int i = 0; i < (int)nodeLat_.size(); i++) { // 每個路口都比一次
        double dy = (nodeLat_[i] - lat) * 111000;    // 緯度差換成公尺：緯度 1 度大約 111 公里
        double dx = (nodeLon_[i] - lon) * 101000;    // 經度差換成公尺：在台中，經度 1 度大約 101 公里
        double d = dx * dx + dy * dy;                // 距離的平方（只是比大小，不用開根號）
        if (best == -1 || d < bestDist) {            // 這是第一個路口，或比目前最近的還近
            best = i;                                // 最近的換成這個路口
            bestDist = d;                            // 記下它的距離
        }
    }
    if (best != -1 && bestDist > MAX_SNAP_METERS * MAX_SNAP_METERS) {   // 最近的路口也太遠（bestDist 是距離的平方）
        return -1;                                   // 當作在範圍外，不要硬吸附到很遠的路上
    }
    return best;                                     // 一個路口都沒有的話還是 -1
}

vector<int> StreetRouter::dijkstra(int fromNode, int maxMeters, int stopNode,
                                   vector<int>& prev, vector<int>& done) const {
    int nodeCount = (int)nodeLat_.size();              // 路口總數
    vector<int> dist(nodeCount, INT_MAX);            // 一開始每個路口都當作「走不到」
    prev.assign(nodeCount, -1);                      // 一開始每個路口都沒有「上一個路口」
    done.clear();                                    // 還沒有確定任何路口

    // priority_queue 預設是「大的先出來」，第三個參數寫 greater 就變成「小的先出來」。
    // 放進去的是（目前的距離, 路口），pair 會先比 first，所以距離小的先出來。
    priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> pq;   // 小的先出來的優先佇列

    dist[fromNode] = 0;                              // 起點走到自己是 0 公尺
    pq.push(make_pair(0, fromNode));                 // 從起點開始

    while (!pq.empty()) {                            // 還有路口等著處理
        int d = pq.top().first;                      // 拿出目前距離最小的那筆：它的距離
        int u = pq.top().second;                     // 這筆是哪個路口
        pq.pop();                                    // 從 queue 拿掉

        if (d > dist[u]) {                           // 過期的紀錄：u 後來找到更短的路，又被放進去過一次
            continue;                                // 跳過，等那筆比較短的就好
        }
        if (d > maxMeters) {                         // 現在最近的都已經超過上限
            break;                                   // 後面拿出來的只會更遠，整個停掉
        }
        done.push_back(u);                           // u 的距離確定了，記下來
        if (u == stopNode) {                         // 拿出要找的終點了
            break;                                   // 它的距離已經確定，提早結束
        }

        for (int k = 0; k < (int)adj_[u].size(); k++) { // 看 u 連出去的每一段路
            int v = adj_[u][k].first;                // 這段路通到哪個路口
            int w = adj_[u][k].second;               // 這段路幾公尺
            if (d + w < dist[v]) {                   // 從 u 走過去，比目前知道的路還短
                dist[v] = d + w;                     // 更新成比較短的距離
                prev[v] = u;                         // 記下：走到 v 之前是 u（畫線時倒推用）
                pq.push(make_pair(dist[v], v));      // 放進 queue，之後輪到它再往外走
            }
        }
    }
    return dist;                                     // 回傳到每個路口的距離
}

vector<pair<int, int>> StreetRouter::reachable(int fromNode, int maxMeters) const {
    vector<pair<int, int>> result;                   // 要回傳的（路口, 公尺）
    if (fromNode < 0 || fromNode >= (int)nodeLat_.size()) { // 起點編號不合法（例如 nearestNode 回傳 -1）
        return result;                               // 回傳空的
    }
    vector<int> prev;                                // dijkstra 會填，這裡用不到
    vector<int> done;                                // dijkstra 會填：上限內、距離確定的路口
    vector<int> dist = dijkstra(fromNode, maxMeters, -1, prev, done); // -1：不用停在某個路口
    for (int i = 0; i < (int)done.size(); i++) {     // 只看 done 裡的路口，不用把幾十萬個路口全部掃一遍
        int node = done[i];                          // 第 i 個確定的路口
        result.push_back(make_pair(node, dist[node])); // 收進結果：（路口, 公尺）
    }
    return result;                                   // 第一筆一定是起點自己（0 公尺）
}

vector<pair<double, double>> StreetRouter::path(int fromNode, int toNode) const {
    vector<pair<double, double>> points;             // 要回傳的（緯度, 經度）
    int nodeCount = (int)nodeLat_.size();              // 路口總數
    if (fromNode < 0 || fromNode >= nodeCount ||     // 起點編號不合法
        toNode < 0 || toNode >= nodeCount) {         // 或終點編號不合法
        return points;                               // 回傳空的
    }
    vector<int> prev;                                // dijkstra 會填：prev[x] = 走到 x 之前的路口
    vector<int> done;                                // dijkstra 會填，這裡用不到
    vector<int> dist = dijkstra(fromNode, INT_MAX, toNode, prev, done); // 不設上限，拿出 toNode 就停
    if (dist[toNode] == INT_MAX) {                   // 終點走不到（兩個路口的街道沒連在一起）
        return points;                               // 回傳空的
    }
    int x = toNode;                                  // 從終點開始往回走
    while (x != -1) {                                // 走到起點後，prev[起點] 是 -1，就停
        points.push_back(make_pair(nodeLat_[x], nodeLon_[x])); // 記下這個路口的座標
        x = prev[x];                                 // 往前一個路口
    }
    reverse(points.begin(), points.end());           // 現在是「終點 → 起點」，反過來變成「起點 → 終點」
    return points;                                   // 回傳整條路
}
