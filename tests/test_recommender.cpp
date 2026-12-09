// Recommender 的測試：score、mbtiLikes（例子跟教學 08 第 1 節一樣）、canVisit、recommend。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "data/data_store.h"
#include "recommend/recommender.h"

using namespace std;

// 0 第二市場（美食＋購物，評分 4.2）、1 國美館（藝文，評分 4.6）
static DataStore twoPlaces() {
    vector<Place> places(2);
    places[0].name = "第二市場";
    places[0].category[1] = true;   // 美食
    places[0].category[4] = true;   // 購物
    places[0].rating = 4.2;
    places[1].name = "國美館";
    places[1].category[0] = true;   // 藝文
    places[1].rating = 4.6;
    DataStore data;
    data.setPlaces(places);
    return data;
}

TEST_CASE("mbtiLikes：查表，打錯或沒填是空的") {
    CHECK(Recommender::mbtiLikes("ESFJ") == vector<int>{1, 4});   // 美食、購物
    CHECK(Recommender::mbtiLikes("INFP") == vector<int>{3, 6});   // 自然、慢活
    CHECK(Recommender::mbtiLikes("").empty());
    CHECK(Recommender::mbtiLikes("ABCD").empty());
}

TEST_CASE("score：教學的例子，ESFJ、美食 3、購物 2") {
    DataStore data = twoPlaces();
    Recommender rec(data);
    TripRequest req;
    req.mbti = "ESFJ";
    req.interest[1] = 3;
    req.interest[4] = 2;
    Settings s;
    CHECK(rec.score(data.place(0), req, s) == doctest::Approx(127));   // 42 + 25 + 36 + 24
    CHECK(rec.score(data.place(1), req, s) == doctest::Approx(46));    // 只有評分
}

TEST_CASE("score：沒勾興趣時每類當 2，MBTI 只看使用者自己的") {
    DataStore data = twoPlaces();
    Recommender rec(data);
    TripRequest req;
    req.mbti = "INTJ";              // 偏好藝文、慢活：國美館適合
    Settings s;
    // 沒勾興趣：每類權重 2 → 國美館 46 + 25 + 2×12 = 95
    CHECK(rec.score(data.place(1), req, s) == doctest::Approx(95));
    // 第二市場不適合 INTJ：42 + 兩類 × 2 × 12 = 90
    CHECK(rec.score(data.place(0), req, s) == doctest::Approx(90));
}

// 5 個地點：0 起點（車站）、1 第二市場 7:00～14:00、2 國美館 9:00～17:00、
// 3 公休的景點、4 夜市 17:00～01:00（25:00）
static DataStore fivePlaces() {
    vector<Place> places(5);
    const char* names[5] = {"臺中車站", "第二市場", "國美館", "公休館", "夜市"};
    int open[5] = {0, 420, 540, -1, 1020};
    int close[5] = {1440, 840, 1020, -1, 1500};
    for (int i = 0; i < 5; i++) {
        places[i].name = names[i];
        places[i].stayMin = 60;
        for (int d = 0; d < 7; d++) {
            places[i].openMin[d] = open[i];
            places[i].closeMin[d] = close[i];
        }
    }
    places[0].isSpot = false;       // 車站只當起點
    places[1].category[1] = true;   // 美食
    places[1].rating = 4.2;
    places[2].category[0] = true;   // 藝文
    places[2].rating = 4.6;
    places[4].category[1] = true;   // 美食
    places[4].rating = 4.5;
    DataStore data;
    data.setPlaces(places);
    return data;
}

TEST_CASE("canVisit：公休、時間重疊不夠待一次都不行") {
    DataStore data = fivePlaces();
    Recommender rec(data);
    TripRequest req;
    req.startMin = 9 * 60;
    req.endMin = 18 * 60;
    CHECK(rec.canVisit(data.place(1), req));        // 第二市場 9:00～14:00 重疊 5 小時
    CHECK_FALSE(rec.canVisit(data.place(3), req));  // 公休
    CHECK(rec.canVisit(data.place(4), req));        // 夜市 17:00 開，到 18:00 重疊 60 分，剛好夠待一次
    req.endMin = 17 * 60 + 30;
    CHECK_FALSE(rec.canVisit(data.place(4), req));  // 只重疊 30 分，不夠待 60 分
}

TEST_CASE("recommend：分數高的在前面，不放起點、一定要去、不想去、去不了的") {
    DataStore data = fivePlaces();
    Recommender rec(data);
    TripRequest req;
    req.startPlace = 0;
    req.startMin = 9 * 60;
    req.endMin = 22 * 60;
    req.interest[1] = 3;                            // 只勾美食
    Settings s;
    // 分數：第二市場 42 + 36 = 78、夜市 45 + 36 = 81、國美館 46
    CHECK(rec.recommend(req, s) == vector<int>{4, 1, 2});
    req.mustGo.insert(4);                           // 夜市已經在行程裡
    req.dontGo.insert(2);                           // 國美館被刪掉
    CHECK(rec.recommend(req, s) == vector<int>{1});
}
