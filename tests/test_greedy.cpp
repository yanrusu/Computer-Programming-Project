// D3 Planner::greedy 和 Planner::ils 的測試。
// 資料和答案是教學 10 附錄 B：例子一測貪婪，例子二測「貪婪卡住、ILS 找到更好的」。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <vector>
#include "planner/planner.h"
#include "planning_fixture.h"

using namespace std;

// 測試用的 Recommender：不算興趣，直接回傳指定的分數（scores[景點編號]）。
// 因為 Recommender::score 是 virtual，Planner 問分數時會問到這裡。
class FixedScores : public Recommender {
public:
    FixedScores(const DataStore& data, const vector<double>& scores)
        : Recommender(data), scores_(scores) {}

    double score(const Place& p, const TripRequest& req, const Settings& s) const override {
        (void)req;
        (void)s;
        return scores_[p.id];
    }

private:
    vector<double> scores_;
};

// 把順序裡每一站的地點編號拿出來，方便比對
static vector<int> idsOf(const vector<ItineraryStop>& stops) {
    vector<int> ids;
    for (const ItineraryStop& st : stops) ids.push_back(st.placeId);
    return ids;
}

TEST_CASE("貪婪：教學例子一，最後總分 26.5") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    FixedScores rec(data, {0, 7.5, 8, 9, 6, 5});   // 台中州廳 7.5、審計新村 8、國美館 9、第二市場 6、草悟道 5
    Planner planner(data, travel, rec);

    // 教學：依序插入台中州廳、第二市場、審計新村、草悟道
    Itinerary it = planner.greedy(routeOf({}), {1, 2, 3, 4, 5}, exampleOneRequest(), Settings());
    CHECK(idsOf(it.stops) == vector<int>{0, 4, 1, 5, 2, 0});
    CHECK(it.totalScore == doctest::Approx(26.5));
    CHECK(it.stops.back().arriveMin == 772);   // 12:52 回到台中車站
}

TEST_CASE("貪婪：一定要去的和吃飯站不會被動到") {
    DataStore data = exampleOneData();
    TableTravel travel(exampleOneTable());
    FixedScores rec(data, {0, 7.5, 8, 9, 6, 5});
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();
    req.endMin = 1020;                             // 9:00～17:00

    // 骨架：台中車站 → 國美館（一定要去）→ 午餐 → 台中車站
    vector<ItineraryStop> skeleton = routeOf({3});
    skeleton.insert(skeleton.begin() + 2, stopOf(ItineraryStop::Meal, -1));
    Itinerary it = planner.greedy(skeleton, {1, 2, 4, 5}, req, Settings());

    // 國美館在午餐前面、午餐還在
    int museumAt = -1;
    int lunchAt = -1;
    for (int i = 0; i < (int)it.stops.size(); i++) {
        if (it.stops[i].placeId == 3) museumAt = i;
        if (it.stops[i].kind == ItineraryStop::Meal) lunchAt = i;
    }
    REQUIRE(museumAt != -1);
    REQUIRE(lunchAt != -1);
    CHECK(museumAt < lunchAt);
    CHECK(it.stops.size() > skeleton.size());      // 有補進新的景點
    CHECK(planner.check(it.stops, req, Settings()).ok);   // 補完還是走得完
}

// 例子二：景點用代號，資料是為了示範貪婪會卡住而設計的
//   0 起點  1 景點A 12:00～15:00 待 30  2 景點B 全天 待 30  3 景點C 9:00～13:00 待 60
//   4 景點D 全天 待 45  5 景點E 12:00～17:00 待 30
static DataStore exampleTwoData() {
    int open[6] = {0, 720, 0, 540, 0, 720};
    int close[6] = {1440, 900, 1440, 780, 1440, 1020};
    int stay[6] = {0, 30, 30, 60, 45, 30};
    vector<Place> places(6);
    for (int i = 0; i < 6; i++) {
        for (int d = 0; d < 7; d++) {
            places[i].openMin[d] = open[i];
            places[i].closeMin[d] = close[i];
        }
        places[i].stayMin = stay[i];
    }
    DataStore data;
    data.setPlaces(places);
    return data;
}

static vector<vector<int>> exampleTwoTable() {
    return {
        {0, 22, 32, 40, 25, 40},
        {22, 0, 34, 18, 39, 18},
        {32, 34, 0, 16, 7, 20},
        {40, 18, 16, 0, 21, 4},
        {25, 39, 7, 21, 0, 25},
        {40, 18, 20, 4, 25, 0},
    };
}

TEST_CASE("ILS：教學例子二，貪婪 22 分卡住，ILS 找到 29 分") {
    DataStore data = exampleTwoData();
    TableTravel travel(exampleTwoTable());
    FixedScores rec(data, {0, 7, 6, 7, 9, 7});     // A 7、B 6、C 7、D 9、E 7
    Planner planner(data, travel, rec);
    TripRequest req = exampleOneRequest();         // 9:00～13:30，從起點出發回到起點

    // 貪婪：起點 → C → B → D → 起點，22 分，12:43 結束
    Itinerary g = planner.greedy(routeOf({}), {1, 2, 3, 4, 5}, req, Settings());
    CHECK(idsOf(g.stops) == vector<int>{0, 3, 2, 4, 0});
    CHECK(g.totalScore == doctest::Approx(22));
    CHECK(g.stops.back().arriveMin == 763);

    // ILS：起點 → D → B → C → A → 起點，29 分，13:13 結束
    Itinerary best = planner.ils(routeOf({}), {1, 2, 3, 4, 5}, req, Settings());
    CHECK(idsOf(best.stops) == vector<int>{0, 4, 2, 3, 1, 0});
    CHECK(best.totalScore == doctest::Approx(29));
    CHECK(best.stops.back().arriveMin == 793);

    // 不用亂數：同樣的輸入再跑一次，結果一模一樣
    Itinerary again = planner.ils(routeOf({}), {1, 2, 3, 4, 5}, req, Settings());
    CHECK(idsOf(again.stops) == idsOf(best.stops));
}
