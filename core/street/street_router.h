#pragma once
// StreetRouter：沿著真的街道量幾公尺，還有地圖上要畫的線。
// 街道來自 OpenStreetMap（先轉成 CSV）。它只量公尺、不存檔，也不懂公車。
//
// 誰會用它：TransitRouter。建圖時拿它量「每個點附近走得到哪些點」，
// 自己換成分鐘、建成步行邊和 YouBike 邊；最後的行程要畫走路的線時也問它。

#include <string>
#include <utility>
#include <vector>

class StreetRouter {
public:
    // 讀街道資料，建成一張圖（路口是點、路段是邊、權重是公尺）。
    // 回傳：讀成功是 true
    bool load(const std::string& csvDir);

    // 離這個座標最近的路口編號。建圖時每個站牌、景點各找一次。
    // 回傳：路口編號；沒有任何路口時回傳 -1
    int nearestNode(double lat, double lon) const;

    // 從 fromNode 出發沿街道走，maxMeters 公尺內走得到哪些路口。
    // 回傳：一串（路口編號, 公尺），包含 fromNode 自己（0 公尺）
    std::vector<std::pair<int, int>> reachable(int fromNode, int maxMeters) const;

    // 兩個路口之間沿街道要經過的座標，畫地圖用。
    // 回傳：一串（緯度, 經度），從 fromNode 排到 toNode；走不到就是空的
    std::vector<std::pair<double, double>> path(int fromNode, int toNode) const;
};
