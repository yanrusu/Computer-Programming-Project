// DataStore 的測試：讀 tests/fixtures/data/ 的 3 個景點、1 個起點用的地點。

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN   // 讓 doctest 幫我們寫 main()
#include "doctest.h"

#include <string>
#include "data/data_store.h"

using namespace std;

static const string DATA_DIR = string(FIXTURE_DIR) + "/data";

TEST_CASE("讀景點和起點用的地點") {
    DataStore data;
    REQUIRE(data.loadAll(DATA_DIR));
    REQUIRE(data.places().size() == 4);            // 3 個景點＋1 個起點用的地點

    const Place& art = data.place(0);              // 國美館
    CHECK(art.id == 0);
    CHECK(art.name == "國立臺灣美術館");
    CHECK(art.lat == doctest::Approx(24.1411));
    CHECK(art.category[0] == true);                // 藝文
    CHECK(art.category[1] == false);
    CHECK(art.category[6] == true);                // 慢活
    CHECK(art.openMin[1] == -1);                   // 星期一（mon）公休
    CHECK(art.openMin[2] == 540);                  // 星期二 9:00 開
    CHECK(art.closeMin[0] == 1080);                // 星期日（sun）18:00 關
    CHECK(art.stayMin == 120);
    CHECK(art.rating == doctest::Approx(4.6));     // 評分可以有小數
    CHECK(art.isSpot == true);

    const Place& night = data.place(1);            // 逢甲夜市：過午夜才關
    CHECK(night.openMin[1] == 17 * 60);
    CHECK(night.closeMin[1] == 25 * 60);           // 01:00 → 加 24 小時變 25:00
    CHECK(night.closeMin[6] == 24 * 60);           // 星期六 16:00-24:00

    CHECK(data.place(2).ticket == 50);             // 草悟道（假的門票，測試用）

    const Place& station = data.place(3);          // 臺中車站：接在景點後面
    CHECK(station.isSpot == false);
    CHECK(station.openMin[3] == 0);                // 全天都可以到
    CHECK(station.closeMin[3] == 24 * 60);
}

TEST_CASE("讀壞掉的檔案：回傳 false，原因有檔名和行號") {
    DataStore data;
    CHECK(data.loadAll(string(FIXTURE_DIR) + "/data_bad") == false);
    CHECK(data.error().find("places.csv 第 3 行") != string::npos);
    CHECK(data.loadAll(string(FIXTURE_DIR) + "/沒有這個資料夾") == false);
}

TEST_CASE("用名字找地點") {
    DataStore data;
    REQUIRE(data.loadAll(DATA_DIR));
    CHECK(data.searchByName("美術館") == vector<int>{0});
    CHECK(data.searchByName("臺中") == vector<int>{3});   // 臺中車站（國立臺灣美術館是「臺灣」，不算）
    CHECK(data.searchByName("道").size() == 1);        // 草悟道
    CHECK(data.searchByName("沒有這個").empty());
}
