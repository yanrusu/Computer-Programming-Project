// StreetRouter 的測試。用 tests/fixtures/street/ 裡手寫的小街道圖，答案都可以手算：
//
//    3 ──300── 4
//    │         │
//   200       250（CSV 裡寫 249.6，測四捨五入）
//    │         │
//    0 ──300── 1 ──500── 2
//
//    5：沒有連到任何路的路口
//
// 從 0 出發：0 是 0、3 是 200、1 是 300、4 是 500（走 0→3→4，比 0→1→4 的 550 短）、2 是 800。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <string>
#include <utility>
#include <vector>
#include "street/street_router.h"

using namespace std;

// FIXTURE_DIR 是 CMakeLists.txt 傳進來的 tests/fixtures 資料夾的完整路徑
static const string STREET_DIR = string(FIXTURE_DIR) + "/street";

TEST_CASE("讀街道：檔案在就成功，不在就失敗") {
    StreetRouter street;
    CHECK(street.load(STREET_DIR) == true);
    CHECK(street.load(STREET_DIR + "/沒有這個資料夾") == false);
}

TEST_CASE("最近的路口") {
    StreetRouter street;
    REQUIRE(street.load(STREET_DIR));

    CHECK(street.nearestNode(24.1401, 120.6801) == 0);   // 路口 0 旁邊
    CHECK(street.nearestNode(24.1417, 120.6829) == 4);   // 路口 4 旁邊
    CHECK(street.nearestNode(24.1400, 120.6875) == 2);   // 路口 2 旁邊

    CHECK(street.nearestNode(24.2000, 120.7000) == -1);  // 離每個路口都好幾公里：在範圍外

    StreetRouter empty;                                  // 沒讀任何資料
    CHECK(empty.nearestNode(24.14, 120.68) == -1);
}

TEST_CASE("reachable：上限內走得到的路口和公尺") {
    StreetRouter street;
    REQUIRE(street.load(STREET_DIR));

    // 從 0 出發、600 公尺內：0、3、1、4，照距離由近到遠。2 要 800 公尺，超過了。
    vector<pair<int, int>> near0 = street.reachable(0, 600);
    REQUIRE(near0.size() == 4);
    CHECK(near0[0] == make_pair(0, 0));
    CHECK(near0[1] == make_pair(3, 200));
    CHECK(near0[2] == make_pair(1, 300));
    CHECK(near0[3] == make_pair(4, 500));

    // 上限放很大：2 是 800，5 沒連到任何路，永遠走不到
    vector<pair<int, int>> all0 = street.reachable(0, 10000);
    CHECK(all0.size() == 5);
    CHECK(all0.back() == make_pair(2, 800));

    // 從 1 出發、250 公尺內：剛好 250 的路口 4 要算進去（249.6 四捨五入成 250）
    vector<pair<int, int>> near1 = street.reachable(1, 250);
    REQUIRE(near1.size() == 2);
    CHECK(near1[0] == make_pair(1, 0));
    CHECK(near1[1] == make_pair(4, 250));

    // 孤立的路口：只走得到自己
    CHECK(street.reachable(5, 10000).size() == 1);

    // 不合法的起點（例如 nearestNode 回傳 -1）：回傳空的
    CHECK(street.reachable(-1, 800).empty());
}

TEST_CASE("path：沿街道經過的座標") {
    StreetRouter street;
    REQUIRE(street.load(STREET_DIR));

    // 0 → 4 最短是 0 → 3 → 4
    vector<pair<double, double>> p = street.path(0, 4);
    REQUIRE(p.size() == 3);
    CHECK(p[0] == make_pair(24.1400, 120.6800));   // 路口 0
    CHECK(p[1] == make_pair(24.1418, 120.6800));   // 路口 3
    CHECK(p[2] == make_pair(24.1418, 120.6830));   // 路口 4

    // 2 → 3 最短是 2 → 1 → 0 → 3（1000 公尺），不是 2 → 1 → 4 → 3（1050 公尺）
    vector<pair<double, double>> q = street.path(2, 3);
    REQUIRE(q.size() == 4);
    CHECK(q[1] == make_pair(24.1400, 120.6830));   // 路口 1
    CHECK(q[2] == make_pair(24.1400, 120.6800));   // 路口 0

    CHECK(street.path(0, 0).size() == 1);          // 起點就是終點：只有一個點
    CHECK(street.path(0, 5).empty());              // 走不到
    CHECK(street.path(0, 99).empty());             // 編號不合法
}
