#include "recommend/recommender.h"

#include <algorithm>   // sort、min、max
using namespace std;

// 把傳進來的 DataStore 記在 data_，之後的函式要用
Recommender::Recommender(const DataStore& data) : data_(data) {}

// ===============================================================
// MBTI：每個 MBTI 偏好的 2 類（A 定的，計劃書 4-6 的表）
// 類別編號 0～6：藝文、美食、文創、自然、購物、單車、慢活
// ===============================================================
struct MbtiLike {
    const char* type;   // 例如 "INTJ"
    int a, b;           // 偏好的兩類
};

static const MbtiLike MBTI_TABLE[16] = {
    {"INTJ", 0, 6}, {"INTP", 0, 3}, {"ENTJ", 4, 1}, {"ENTP", 2, 1},
    {"INFJ", 0, 6}, {"INFP", 3, 6}, {"ENFJ", 2, 1}, {"ENFP", 2, 5},
    {"ISTJ", 0, 1}, {"ISFJ", 6, 1}, {"ESTJ", 3, 4}, {"ESFJ", 1, 4},
    {"ISTP", 5, 3}, {"ISFP", 3, 2}, {"ESTP", 5, 4}, {"ESFP", 1, 5},
};

vector<int> Recommender::mbtiLikes(const string& mbti) {
    for (const MbtiLike& m : MBTI_TABLE) {           // 16 個一個一個比
        if (mbti == m.type) return {m.a, m.b};       // 找到就回傳它偏好的兩類
    }
    return {};                                       // 沒填或打錯：空的
}

bool Recommender::fitsMbti(const Place& p, const string& mbti) {
    for (int k : mbtiLikes(mbti)) {                  // 這個 MBTI 偏好的每一類
        if (p.category[k]) return true;              // 景點有這一類就算適合
    }
    return false;                                    // 沒填 MBTI 的話迴圈不會跑，一定是 false
}

double Recommender::score(const Place& p, const TripRequest& req, const Settings& s) const {
    // 公式（計劃書 4-6）：
    //   評分 × 10 ＋ 適合使用者的 MBTI 加 25 ＋ 景點每個類別的權重 × 12
    // 對答案用的例子（教學 08 第 1 節）：
    //   使用者 ESFJ、勾「美食 3、購物 2」，第二市場（美食＋購物，評分 4.2）是 127 分，國美館（藝文，4.6）是 46 分。

    bool noInterest = true;                          // 使用者是不是一類都沒勾
    for (int x : req.interest) {
        if (x > 0) noInterest = false;
    }

    double total = p.rating * s.ratingWeight;        // 評分 × 10
    if (fitsMbti(p, req.mbti)) total += s.mbtiBonus;     // 適合使用者的 MBTI

    for (int k = 0; k < 7; k++) {                    // 景點的每一類
        if (!p.category[k]) continue;                // 景點沒有這一類，跳過
        int weight = noInterest ? s.defaultInterest : req.interest[k];   // 沒勾興趣時每類都當 2
        total += weight * s.interestWeight;          // 權重 × 12
    }
    return total;
}

// 畫面上灰色不能選的景點，就是這裡回傳 false 的
bool Recommender::canVisit(const Place& p, const TripRequest& req) const {
    int open = p.openMin[req.weekday];               // 這天幾點開門
    int close = p.closeMin[req.weekday];             // 這天幾點關門
    if (open == -1) {                                // -1 是公休
        return false;                                // 去不了
    }
    // 兩段時間重疊多久 = 晚的結束 - 早的開始（取比較小的結束、比較大的開始）
    int overlap = min(close, req.endMin) - max(open, req.startMin);
    if (overlap < p.stayMin) {                       // 重疊的時間不夠待一次
        return false;                                // 去不了
    }
    return true;                                     // 去得了
}

vector<int> Recommender::recommend(const TripRequest& req, const Settings& s) const {
    // 1. 先挑出可以推薦的景點，同時把分數算好存起來（排序時才不用一直重算）
    vector<int> answer;                              // 可以推薦的景點編號
    vector<double> scoreOf(data_.places().size(), 0);   // scoreOf[編號] = 分數
    for (int i = 0; i < (int)data_.places().size(); i++) {   // 每個地點
        const Place& p = data_.place(i);             // 這個地點
        if (!p.isSpot) continue;                     // 不是景點（例如臺中車站）
        if (i == req.startPlace || i == req.endPlace) continue;   // 起點、終點本身
        if (req.mustGo.count(i) > 0) continue;       // 已經在行程裡了
        if (req.dontGo.count(i) > 0) continue;       // 被刪掉的
        if (!canVisit(p, req)) continue;             // 這天去不了
        scoreOf[i] = score(p, req, s);               // 算分數
        answer.push_back(i);                         // 收起來
    }

    // 2. 照分數由高到低排；同分的話評分高的在前面。
    //    sort 的第三個參數是「a 要不要排在 b 前面」，這裡用 lambda 寫（教學 10 第 6 節）
    sort(answer.begin(), answer.end(), [&](int a, int b) {
        if (scoreOf[a] != scoreOf[b]) {              // 分數不一樣
            return scoreOf[a] > scoreOf[b];          // 分數高的在前面
        }
        return data_.place(a).rating > data_.place(b).rating;   // 同分：評分高的在前面
    });
    return answer;                                   // 回傳全部，TripSession 只拿前 30 個
}
