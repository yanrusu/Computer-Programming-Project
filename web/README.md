# web

地圖網頁放這裡。

- `map.html`：樣板，用 Leaflet 畫地圖。這個要進 Git。
- `places.js`、`trip_data.js`、`routes.js`：C++ 的 `WebExporter` 寫的（`routes.js` 是全部公車路線，第一次才寫），不進 Git。
- 用法：跑 `./build/ttp`，排好之後打開 `web/map.html`。

用 `.js` 不用 `.json` 是因為瀏覽器用 `file://` 直接打開本機網頁時讀不到 `.json`，但 `<script src>` 載得到 `.js`。
打開網頁要有網路，地圖圖磚是從網路上抓的。
