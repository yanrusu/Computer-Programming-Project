cmake_minimum_required(VERSION 3.16)
project(TaichungTransitPlanner LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Qt 版和抓資料工具要裝 Qt 才編得起來，所以預設關掉。
# 要編的時候：cmake -S . -B build -DBUILD_QT=ON
option(BUILD_QT "編 Qt 版和抓資料工具" OFF)

# ---------------------------------------------------------------
# core：所有計算的程式都在這裡，編成一個靜態程式庫。
# console、Qt、測試、工具都連結同一個 core，計算只寫一次。
# 新增 .cpp 記得加進這個清單（.h 不用加），不然會看到 undefined reference。
# ---------------------------------------------------------------
add_library(core STATIC
    # 資料
    core/data/data_store.cpp

    # 交通
    core/street/street_router.cpp
    core/transit/fake_travel.cpp
    core/transit/transit_router.cpp

    # 費用
    core/cost/cost_calculator.cpp

    # 推薦
    core/recommend/recommender.cpp

    # 排行程：Planner 是 D1～D4，Advisor 是 D5～D7
    core/planner/planner.cpp
    core/planner/advisor.cpp

    # 服務層和網頁輸出
    core/session/trip_session.cpp
    core/session/web_exporter.cpp
)
# #include "transit/fake_travel.h" 這種寫法，從 core/ 開始找
target_include_directories(core PUBLIC core)

# ---------------------------------------------------------------
# console 版，執行檔叫 ttp
# ---------------------------------------------------------------
add_executable(ttp apps/console/main.cpp apps/console/input.cpp)
target_link_libraries(ttp PRIVATE core)

# ---------------------------------------------------------------
# B 自己測交通和排行程用的工具，執行檔叫 ttp_dev（不是正式介面）
# ---------------------------------------------------------------
add_executable(ttp_dev apps/devtool/main.cpp)
target_link_libraries(ttp_dev PRIVATE core)

# ---------------------------------------------------------------
# 測試：每個模組一個 tests/test_模組.cpp。
# 加新的測試就照下面三行抄一組，改名字就好。
# ---------------------------------------------------------------
enable_testing()

add_executable(test_smoke tests/test_smoke.cpp)
target_link_libraries(test_smoke PRIVATE core)
add_test(NAME smoke COMMAND test_smoke)

add_executable(test_street tests/test_street.cpp)
target_link_libraries(test_street PRIVATE core)
# 測試資料的資料夾。測試程式裡寫 FIXTURE_DIR 就拿得到這個路徑
target_compile_definitions(test_street PRIVATE FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME street COMMAND test_street)

add_executable(test_fake_travel tests/test_fake_travel.cpp)
target_link_libraries(test_fake_travel PRIVATE core)
add_test(NAME fake_travel COMMAND test_fake_travel)

# D1 check、D2 mealSlots
add_executable(test_timeline tests/test_timeline.cpp)
target_link_libraries(test_timeline PRIVATE core)
add_test(NAME timeline COMMAND test_timeline)

# D4 mustGoCheck
add_executable(test_conflict tests/test_conflict.cpp)
target_link_libraries(test_conflict PRIVATE core)
add_test(NAME conflict COMMAND test_conflict)

# D3 greedy、ils
add_executable(test_greedy tests/test_greedy.cpp)
target_link_libraries(test_greedy PRIVATE core)
add_test(NAME greedy COMMAND test_greedy)

# Recommender：分數、MBTI、canVisit、推薦清單
add_executable(test_recommender tests/test_recommender.cpp)
target_link_libraries(test_recommender PRIVATE core)
add_test(NAME recommender COMMAND test_recommender)

# DataStore：讀 tests/fixtures/data 的小資料
add_executable(test_data_store tests/test_data_store.cpp)
target_link_libraries(test_data_store PRIVATE core)
target_compile_definitions(test_data_store PRIVATE FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME data_store COMMAND test_data_store)

# CostCalculator：三個小計
add_executable(test_cost tests/test_cost.cpp)
target_link_libraries(test_cost PRIVATE core)
add_test(NAME cost COMMAND test_cost)

# Advisor：D5 建議、D6 就近替換、D7 時間條
add_executable(test_advisor tests/test_advisor.cpp)
target_link_libraries(test_advisor PRIVATE core)
add_test(NAME advisor COMMAND test_advisor)

# TransitRouter：讀 tests/fixtures/transit 的小路網
add_executable(test_transit tests/test_transit.cpp)
target_link_libraries(test_transit PRIVATE core)
target_compile_definitions(test_transit PRIVATE FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME transit COMMAND test_transit)

# ---------------------------------------------------------------
# Qt 版和抓資料工具（需要 Qt）
# ---------------------------------------------------------------
if(BUILD_QT)
    add_subdirectory(apps/qt)
    add_subdirectory(tools)
endif()
