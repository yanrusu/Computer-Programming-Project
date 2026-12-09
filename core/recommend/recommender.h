#pragma once
// Recommender：替景點打分數、判斷這天去不去得了、列出推薦清單。
// 只看景點本身和使用者的興趣，不管交通，也不排順序。
//
// 誰會用它：TripSession 拿推薦清單當候選；Planner 的 greedy 問分數；Advisor 排序時也問分數。

#include <vector>
#include "data/data_store.h"
#include "data/types.h"

class Recommender {
public:
    // 建立的時候把 DataStore 交給它，recommend 才看得到所有景點
    Recommender(const DataStore& data);

    // 有 virtual 函式的類別，解構子也要是 virtual（教學 04 第 5 節）
    virtual ~Recommender() {}

    // 一個景點幾分，越高越推薦（計劃書 4-6）：
    //   評分 × 10 ＋ 適合使用者的 MBTI 加 25 ＋ 景點每個類別的權重 × 12
    // 權重是使用者對那一類的興趣強度（沒勾是 0）；完全沒勾興趣時每類都當 2。
    // 加 virtual 是為了測試：Planner 的貪婪、ILS 測試會繼承 Recommender，換成固定的分數
    // （tests/test_greedy.cpp）。寫法不受影響，照常在 recommender.cpp 實作就好。
    virtual double score(const Place& p, const TripRequest& req, const Settings& s) const;

    // 這個 MBTI 偏好哪 2 類，回傳類別編號（0～6）。沒填或不是 16 型之一就回傳空的。
    // 景點只要有其中一類，就算適合這個 MBTI。介面勾興趣時也用它提示。
    // static：不用先建一個 Recommender 就能呼叫，寫 Recommender::mbtiLikes("INFP")
    static std::vector<int> mbtiLikes(const std::string& mbti);

    // 這個景點這一天去不去得了。
    // 公休、或開放時間跟使用者的出發～結束時間重疊太少（不夠待一次），就是 false
    bool canVisit(const Place& p, const TripRequest& req) const;

    // 推薦清單：回傳景點編號，分數高的在前面。
    // 已經在行程裡的（mustGo）、被刪掉的（dontGo）、去不了的都不放
    std::vector<int> recommend(const TripRequest& req, const Settings& s) const;

private:
    const DataStore& data_;         // 查景點用

    // 景點 p 適不適合這個 MBTI（有它偏好的其中一類）
    static bool fitsMbti(const Place& p, const std::string& mbti);
};
