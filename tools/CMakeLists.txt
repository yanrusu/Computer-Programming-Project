# 離線工具：抓 TDX、抓 OpenStreetMap 街道、整理站到站票價表。
# 主程式只讀它們產生的 CSV。
#
# 11/30 起抓資料改用 Python（只用內建函式庫，不用編譯）：
#   python3 tools/fetch_tdx.py         需要最外層 .env 的 TDX 金鑰，存到 data/raw/tdx/
#   python3 tools/convert_transit.py   轉成 data/csv/ 的公車、YouBike CSV
# 欄位寫在討論 repo 的 docs/data_schema.md。
#
# 所以這裡沒有要編譯的東西。
message(STATUS "抓資料工具是 Python，不用編譯")
