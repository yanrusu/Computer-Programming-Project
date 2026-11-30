#include "street/street_router.h"
using namespace std;

// 整個 StreetRouter 的想法（教學 10 第 2 節、教學 06 第 8 節）：
// - 把街道想成一張圖：每個路口是一個點，每段路是一條邊，邊的長度是公尺。
// - 站牌、景點的座標通常不剛好在路口上，所以先找「離它最近的路口」。
// - 從一個路口跑課本的 Dijkstra，超過距離上限就停，就知道附近每個路口走幾公尺。
// - 它只量公尺。換成分鐘、建邊、存檔都是 TransitRouter 的事。

bool StreetRouter::load(const string& csvDir) {
    // TODO 讀街道 CSV，建圖。
    //
    // 這裡要做的事：
    // 1. 讀 street_nodes.csv：每個路口有編號和座標，存進 vector（編號就是陣列位置）。
    // 2. 讀 street_edges.csv：每段路有兩端的路口和長度（公尺），
    //    存成鄰接串列 vector<vector<pair<int, int>>>，兩個方向都要加（路可以雙向走）。
    return false;
}

int StreetRouter::nearestNode(double lat, double lon) const {
    // TODO 找離 (lat, lon) 最近的路口。
    //
    // 這裡要做的事：
    // 1. 路口一個一個比距離，留下最近的。
    //    距離可以用簡化的算法：緯度差 × 111000、經度差 × 101000，當作公尺，比平方和就好。
    // 2. 每個點只在建圖時找一次，一個一個比就夠快。
    //    真的太慢再改成格子法（教學 06 第 8 節）。
    return -1;
}

vector<pair<int, int>> StreetRouter::reachable(int fromNode, int maxMeters) const {
    // TODO 從 fromNode 出發，maxMeters 公尺內走得到的路口。
    //
    // 這裡要做的事：
    // 1. 課本的 Dijkstra（用 priority_queue），權重是公尺。
    // 2. 只多一行：從 queue 拿出來的距離已經超過 maxMeters，就 break。
    //    （後面拿出來的只會更遠）
    // 3. 把 dist <= maxMeters 的路口和它的公尺數 push_back 進結果。
    vector<pair<int, int>> result;
    return result;
}

vector<pair<double, double>> StreetRouter::path(int fromNode, int toNode) const {
    // TODO 沿街道的路線座標。
    //
    // 這裡要做的事：
    // 1. 跟 reachable 一樣跑 Dijkstra（不用距離上限，拿出 toNode 就可以停），
    //    多記一個 prev 陣列：prev[x] = 走到 x 之前的那個路口。
    // 2. 從 toNode 開始，一直往 prev 走回 fromNode，把每個路口的座標 push_back 進去。
    // 3. 這樣得到的是「終點到起點」，最後用 reverse 反過來。
    vector<pair<double, double>> points;
    return points;
}
