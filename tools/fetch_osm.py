"""從 OpenStreetMap 抓台中的街道，轉成 StreetRouter 要讀的 CSV。

用法（在 repo 最外層執行，不用金鑰）：
    python3 tools/fetch_osm.py               抓＋轉（範圍切成 8×8 塊分開抓，已經抓過的塊會跳過）
    python3 tools/fetch_osm.py --no-fetch    不抓，只用 data/raw/osm/ 裡已經有的塊重新轉

寫出：
    data/csv/street_nodes.csv   id,lat,lon          路口和轉彎點，id 從 0 開始連續編號
    data/csv/street_edges.csv   from,to,meters      兩個點之間的路段長度（雙向的路寫一筆）

範圍和規則：
    - 只抓 BBOX 這一塊（台中市區到豐原、清水、台中港），全台中太大。範圍外的站牌、景點走不到路，
      TransitRouter 會把它們當作「離街道太遠」，不連步行邊。
    - 不收不能走路的路（國道、快速道路），也不收停車場和巷弄裡的服務道路、農路，檔案才不會太大。
    - 只留「最大的一塊連在一起的路網」，零碎沒接上的小路段丟掉，免得站牌吸附到那裡就哪裡都走不到。
只用 Python 內建的函式庫。
"""

import argparse                 # 讀命令列參數
import time                     # 失敗時等一下再試
import json                     # 讀寫 JSON
import math                     # 算距離
import sys                      # 出錯時結束程式
import urllib.error             # 網路錯誤
import urllib.parse             # 組表單
import urllib.request           # 發出網路請求
from pathlib import Path        # 處理檔案路徑

ROOT = Path(__file__).resolve().parent.parent    # repo 最外層
RAW_DIR = ROOT / "data" / "raw" / "osm"         # 抓下來的原始資料（不進 Git），一塊一個檔
OUT_DIR = ROOT / "data" / "csv"                  # CSV 寫到這裡
OVERPASS_URLS = [                                # OpenStreetMap 的查詢服務；主站忙的時候換別台試
    "https://overpass-api.de/api/interpreter",
    "https://overpass.kumi.systems/api/interpreter",
    "https://overpass.private.coffee/api/interpreter",
]

BBOX = (24.05, 120.52, 24.30, 120.80)            # 範圍：（南, 西, 北, 東）
TILES = 8                                        # 一次抓整塊會逾時，切成 8×8 塊分開抓（每塊約 3.5 公里見方）

# 不收的道路種類：不能走路的、服務道路、農路、還沒蓋好的
SKIP_HIGHWAY = ("motorway|motorway_link|trunk|trunk_link|service|track|bridleway|construction|"
                "proposed|planned|abandoned|raceway|bus_guideway|platform|rest_area|services|elevator")

QUERY = """
[out:json][timeout:300];
way["highway"]["highway"!~"^(%s)$"]["access"!~"^(private|no)$"]["foot"!="no"](%.4f,%.4f,%.4f,%.4f);
(._;>;);
out skel qt;
"""


def tile_bbox(row, col):
    """第 row 列、第 col 行那一塊的範圍（南, 西, 北, 東）。"""
    south, west, north, east = BBOX
    dlat = (north - south) / TILES
    dlon = (east - west) / TILES
    return (south + row * dlat, west + col * dlon, south + (row + 1) * dlat, west + (col + 1) * dlon)


def fetch():
    """一塊一塊向 Overpass 查詢，存成 data/raw/osm/tile<TILES>_<列>_<行>.json。已經有的塊跳過。"""
    RAW_DIR.mkdir(parents=True, exist_ok=True)
    for row in range(TILES):
        for col in range(TILES):
            out = RAW_DIR / ("tile%d_%d_%d.json" % (TILES, row, col))
            if out.exists():
                print("  第 %d-%d 塊已經有了，跳過" % (row, col))
                continue
            query = QUERY % ((SKIP_HIGHWAY,) + tile_bbox(row, col))
            data = urllib.parse.urlencode({"data": query}).encode("utf-8")
            for attempt in range(10):                # 伺服器忙的話最多試 10 次，每次換一台
                url = OVERPASS_URLS[attempt % len(OVERPASS_URLS)]
                request = urllib.request.Request(url, data=data,
                                                 headers={"User-Agent": "taichung-transit-planner-course-project"})
                try:
                    with urllib.request.urlopen(request, timeout=600) as response:
                        body = response.read()
                    break
                except (urllib.error.HTTPError, urllib.error.URLError) as error:
                    if attempt == 9:
                        sys.exit("第 %d-%d 塊抓不下來（%s），晚一點再跑一次，已經抓好的塊會跳過" % (row, col, error))
                    wait = min(30 * (attempt + 1), 180)   # 一次比一次等久，最多 3 分鐘
                    print("  第 %d-%d 塊失敗（%s），等 %d 秒再試……" % (row, col, error, wait))
                    time.sleep(wait)
            out.write_bytes(body)
            print("  第 %d-%d 塊：%d KB" % (row, col, len(body) // 1024))
            time.sleep(5)                            # 每塊之間停一下，不要佔用公用伺服器


def meters(lat1, lon1, lat2, lon2):
    """兩個座標的直線距離（公尺），haversine 公式。"""
    r = 6371000.0
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * r * math.asin(math.sqrt(a))


def convert():
    """streets.json → street_nodes.csv、street_edges.csv。"""
    files = sorted(RAW_DIR.glob("tile%d_*.json" % TILES))
    if not files:
        sys.exit("data/raw/osm/ 裡沒有資料，先不要加 --no-fetch")
    position = {}                                # OSM 的點編號 → (緯度, 經度)
    ways = {}                                    # OSM 的路編號 → 依序經過的點（跨兩塊的路兩邊都有，用編號去掉重複）
    for path in files:
        for el in json.loads(path.read_text(encoding="utf-8"))["elements"]:
            if el["type"] == "node":
                position[el["id"]] = (el["lat"], el["lon"])
            elif el["type"] == "way":
                ways[el["id"]] = el["nodes"]
    ways = list(ways.values())
    print("原始資料：" + str(len(position)) + " 個點、" + str(len(ways)) + " 條路")

    # 每條路相鄰的兩個點就是一段路。同一段出現兩次的話留短的
    length = {}                                  # (小編號, 大編號) → 公尺
    for refs in ways:
        for a, b in zip(refs, refs[1:]):
            if a == b or a not in position or b not in position:
                continue
            key = (min(a, b), max(a, b))
            m = meters(position[a][0], position[a][1], position[b][0], position[b][1])
            if key not in length or m < length[key]:
                length[key] = m

    # 找最大的一塊連在一起的路網（並查集：一開始每個點自己一組，有路相連就合併）
    parent = {}
    def find(x):
        while parent.setdefault(x, x) != x:
            parent[x] = parent[parent[x]]        # 順便把路縮短，下次找比較快
            x = parent[x]
        return x
    for a, b in length:
        ra, rb = find(a), find(b)
        if ra != rb:
            parent[ra] = rb
    size = {}
    for x in list(parent):
        root = find(x)
        size[root] = size.get(root, 0) + 1
    biggest = max(size, key=size.get)
    keep = sorted(x for x in parent if find(x) == biggest)
    print("最大的一塊路網：" + str(len(keep)) + " 個點（丟掉 " + str(len(parent) - len(keep)) + " 個零碎的點）")

    # 重新編號成 0、1、2…，寫出 CSV
    new_id = {old: i for i, old in enumerate(keep)}
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    with (OUT_DIR / "street_nodes.csv").open("w", encoding="utf-8", newline="\n") as f:
        f.write("id,lat,lon\n")
        for old in keep:
            f.write("%d,%.6f,%.6f\n" % (new_id[old], position[old][0], position[old][1]))
    edge_count = 0
    with (OUT_DIR / "street_edges.csv").open("w", encoding="utf-8", newline="\n") as f:
        f.write("from,to,meters\n")
        for (a, b), m in sorted(length.items()):
            if a in new_id and b in new_id:
                f.write("%d,%d,%d\n" % (new_id[a], new_id[b], max(1, int(round(m)))))
                edge_count += 1
    print("寫出 street_nodes.csv：" + str(len(keep)) + " 筆、street_edges.csv：" + str(edge_count) + " 筆")


def main():
    parser = argparse.ArgumentParser(description="OpenStreetMap 街道 → data/csv/ 的 street_nodes、street_edges")
    parser.add_argument("--no-fetch", action="store_true", help="不重抓，只用已經抓下來的檔案重新轉")
    args = parser.parse_args()
    if not args.no_fetch:
        fetch()
    convert()


if __name__ == "__main__":
    main()
