# data/csv

整理好的 CSV 放這裡，主程式只讀這個資料夾。欄位寫在討論 repo 的 `docs/data_schema.md`。

公車、YouBike 的 CSV 是程式產生的，不要手改：

```bash
python3 tools/fetch_tdx.py         # 需要最外層 .env 的 TDX 金鑰
python3 tools/convert_transit.py
```

`places.csv` 是 C 的 Google 試算表 `taichung_attractions` 直接匯出的（格式見 `docs/data_schema.md`）；`origins.csv` 是起點、終點用的車站，手動整理。
