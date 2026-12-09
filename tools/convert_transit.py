"""把抓下來的原始資料轉成 TransitRouter 要讀的 CSV（data/csv/）。

用法（在 repo 最外層執行，先跑過 fetch_tdx.py）：
    python3 tools/convert_transit.py
測試用：可以指定別的資料夾
    python3 tools/convert_transit.py --raw 原始資料夾 --out 輸出資料夾

寫出的檔案（欄位見討論 repo 的 docs/data_schema.md）：
    stops.csv          id,name,lat,lon                   每個公車站牌
    routes.csv         id,name,estimated                 每條路線的每個方向一筆；estimated 是 1 表示班次是估計的
    route_stops.csv    route_id,seq,stop_id,offset       依序經過哪些站；offset = 從第一站發車起算幾分鐘到這站
    departures.csv     route_id,day_type,time            第一站的每一班發車時間；day_type 是 weekday 或 holiday
    bike_stations.csv  id,name,lat,lon                   YouBike 站
    shapes.csv         route_id,seq,lat,lon              路線形狀，畫地圖用

資料從哪裡來（2026-11-30 實際抓過，TDX 的台中公車站牌資料不完整，所以混著用）：
    站牌、路線依序經過哪些站   臺中市政府開放資料「臺中市市區公車站牌資料」（raw/taichung/bus_stops_details.csv）
    每一班的時刻              TDX 每日班表 DailyTimeTable（raw/tdx/bus_daily_timetable_<日期>.json）
                              TDX 只給「今天」的班表，平日、假日各抓一天；還沒抓假日的話，假日先用平日的班次。
                              它的站牌編號是壞的（每站都寫成第一站），但站序和時刻是對的，所以用站序對到市府的站牌。
    其他路線的班表            TDX 一般班表 Schedule（raw/tdx/bus_schedule.json），台中只有少數路線有
    還是沒有班表的路線        用估計的班距：EST_FIRST 到 EST_LAST，每 EST_HEADWAY 分鐘一班，每站時間用距離估。
                              routes.csv 的 estimated 是 1，畫面和報告要說明「班次是估計的」。
    路線形狀、YouBike 站      TDX（raw/tdx/bus_shape.json、raw/tdx/bike_station.json）

票價（fares.csv）還沒做：TDX 的台中票價只寫「里程計費」，沒有金額，要照市府的里程票價規則算（待研究）。

共同規則：UTF-8、第一行是欄位名稱、欄位裡沒有逗號（名稱裡的逗號換成全形「，」）、時間寫成 09:30。
"""

import argparse                 # 讀命令列參數
import csv                      # 讀市府的 CSV
import datetime                 # 從每日班表的日期判斷是平日還是假日
import io                       # 把字串當檔案讀
import json                     # 讀 JSON
import math                     # 算距離
import re                       # 從路線形狀字串裡拿出數字
import statistics               # 取中位數、眾數
from pathlib import Path        # 處理檔案路徑

ROOT = Path(__file__).resolve().parent.parent    # repo 最外層
BUS_METERS_PER_MIN = 250        # 沒有每站時刻時，用距離估車程：每分鐘 250 公尺（時速 15 公里）
EST_FIRST = 6 * 60              # 沒有班表的路線：首班車 06:00（估計的）
EST_LAST = 22 * 60              # 末班車 22:00（估計的）
EST_HEADWAY = 30                # 每 30 分鐘一班（估計的；2026-12-09 從 20 改成 30）
WEEKDAYS = ("Monday", "Tuesday", "Wednesday", "Thursday", "Friday")   # 平日
WEEKEND = ("Saturday", "Sunday")                                      # 假日


# ---------------------------------------------------------------
# 小工具
# ---------------------------------------------------------------

def load_json(path):
    """讀一個 JSON 檔，沒有這個檔就回傳空的 list。"""
    if not path.exists():
        print("  （沒有 " + path.name + "，跳過）")
        return []
    return json.loads(path.read_text(encoding="utf-8"))


def clean(text):
    """名稱裡的逗號換成全形，CSV 才不會亂；去掉換行和前後空白。"""
    return str(text or "").replace(",", "，").replace("\n", " ").strip()


def zh(name_obj):
    """TDX 的名稱是 {"Zh_tw": "…", "En": "…"}，拿中文。"""
    if isinstance(name_obj, dict):
        return clean(name_obj.get("Zh_tw") or name_obj.get("En") or "")
    return clean(name_obj)


def meters(lat1, lon1, lat2, lon2):
    """兩個座標的直線距離（公尺），haversine 公式。"""
    r = 6371000.0
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * r * math.asin(math.sqrt(a))


def to_minutes(text):
    """「09:30」→ 570。格式不對回傳 None。"""
    try:
        hour, minute = str(text).strip().split(":")[:2]
        return int(hour) * 60 + int(minute)
    except ValueError:
        return None


def to_clock(minutes):
    """570 →「09:30」；過午夜的 1470 →「24:30」。"""
    return "%02d:%02d" % (minutes // 60, minutes % 60)


def route_id(name, direction):
    """路線編號：路線名稱＋方向，例如 300_0（去程）、黃11_1（返程）。"""
    return name + "_" + str(direction)


def day_types(service_day):
    """一般班表的 ServiceDay 是 {"Monday": 1, …}，回傳這班車跑哪幾種日子。"""
    if not service_day:                          # 沒寫就當作每天都有
        return ["weekday", "holiday"]
    types = []
    if any(service_day.get(d) for d in WEEKDAYS):
        types.append("weekday")
    if any(service_day.get(d) for d in WEEKEND):
        types.append("holiday")
    return types


def write_csv(path, header, rows):
    """寫一個 CSV：第一行是欄位名稱，之後每一筆一行。"""
    with path.open("w", encoding="utf-8", newline="\n") as f:
        f.write(",".join(header) + "\n")
        for row in rows:
            f.write(",".join(str(x) for x in row) + "\n")
    print("  " + path.name + "：" + str(len(rows)) + " 筆")


# ---------------------------------------------------------------
# 站牌和路線：市府的站牌資料
# ---------------------------------------------------------------

def load_gov_routes(path):
    """回傳 (stops, routes)。
    stops：站牌編號 → (名稱, 緯度, 經度)
    routes：(路線名稱, 方向) → {"toward": 往哪裡, "stops": [(站序, 站牌編號), …] 照站序排好}
    """
    stops = {}
    routes = {}
    if not path.exists():
        print("  （沒有 " + path.name + "，請先跑 fetch_tdx.py）")
        return stops, routes
    text = path.read_text(encoding="utf-8-sig").lstrip("﻿")   # 檔案開頭有兩個 BOM，都去掉
    for row in csv.DictReader(io.StringIO(text)):
        try:
            lat, lon = float(row["緯度"]), float(row["經度"])
            seq = int(row["站序"])
        except (ValueError, KeyError, TypeError):
            continue                             # 數字壞掉的一行跳過
        if lat == 0 or lon == 0:                 # 沒有座標的站牌，沒辦法走過去
            continue
        name = clean(row["路線名稱"])
        direction = 0 if row["去返程"].strip() == "去" else 1   # TDX 也是 0 去程、1 返程
        sid = "TXG" + row["站點編號"].strip()     # 跟 TDX 的 StopUID 同一種寫法
        stops.setdefault(sid, (clean(row["站點名稱"]), lat, lon))
        route = routes.setdefault((name, direction), {"toward": clean(row["往"]), "stops": []})
        route["stops"].append((seq, sid))
    for route in routes.values():
        route["stops"].sort()                    # 照站序排
    return stops, routes


def distance_offsets(stop_ids, stops):
    """用站與站的直線距離估「從第一站起算幾分鐘到這站」。"""
    offsets = [0]
    total = 0.0
    for i in range(1, len(stop_ids)):
        a, b = stops[stop_ids[i - 1]], stops[stop_ids[i]]
        total += meters(a[1], a[2], b[1], b[2])
        offsets.append(int(round(total / BUS_METERS_PER_MIN)))
    return offsets


# ---------------------------------------------------------------
# 班表
# ---------------------------------------------------------------

def trip_times(trip):
    """一班車照站序排好的 [(站序, 分鐘), …]；過午夜的時刻往後加 24 小時，時間不會倒退。"""
    times = []
    for st in sorted(trip.get("StopTimes") or [], key=lambda s: s.get("StopSequence", 0)):
        t = to_minutes(st.get("DepartureTime") or st.get("ArrivalTime") or "")
        if t is None:
            continue
        while times and t < times[-1][1] - 720:  # 比上一站早超過 12 小時，就是過午夜了
            t += 1440
        times.append((st.get("StopSequence", 0), t))
    return times


def load_daily(raw_dir):
    """讀每一天的每日班表，回傳 ({(路線名稱, 方向): [(這班車每站時刻, 日子類型), …]}, 有沒有假日的)。"""
    trips_of = {}
    has_holiday = False
    for path in sorted(raw_dir.glob("bus_daily_timetable_*.json")):
        date = datetime.date.fromisoformat(path.stem[-10:])
        day = "holiday" if date.weekday() >= 5 else "weekday"   # weekday()：星期一是 0，星期六是 5
        has_holiday = has_holiday or day == "holiday"
        items = json.loads(path.read_text(encoding="utf-8"))
        print("  每日班表 " + path.stem[-10:] + "（" + ("假日" if day == "holiday" else "平日") + "）：" + str(len(items)) + " 筆")
        for item in items:
            key = (zh(item.get("SubRouteName")) or zh(item.get("RouteName")), item.get("Direction", 0))
            for trip in item.get("Timetables") or []:
                times = trip_times(trip)
                if times:
                    trips_of.setdefault(key, []).append((times, day))
    return trips_of, has_holiday


def schedule_departures(item):
    """一般班表裡一條路線的發車時間：每一班的第一個時刻，或首班車加班距。回傳 {(日子類型, 分鐘)}。"""
    found = set()
    for trip in item.get("Timetables") or []:
        times = trip_times(trip)
        if times:
            for day in day_types(trip.get("ServiceDay")):
                found.add((day, times[0][1]))
    for freq in item.get("Frequencys") or []:
        start = to_minutes(freq.get("StartTime") or "")
        end = to_minutes(freq.get("EndTime") or "")
        low = freq.get("MinHeadwayMins") or 0
        high = freq.get("MaxHeadwayMins") or low
        headway = int(round((low + high) / 2))   # 班距取最短和最長的平均
        if start is None or end is None or headway <= 0:
            continue
        for day in day_types(freq.get("ServiceDay")):
            t = start
            while t <= end:                      # 首班車開始，每隔一個班距一班，到末班車
                found.add((day, t))
                t += headway
    return found


def build_timetable(routes, stops, daily, schedule, has_holiday):
    """每條路線的 offset 和發車時間。回傳 (offsets_of, departures, 統計)。"""
    schedule_of = {}
    for item in schedule:
        key = (zh(item.get("SubRouteName")) or zh(item.get("RouteName")), item.get("Direction", 0))
        schedule_of[key] = item
    offsets_of = {}
    departures = []
    estimated_routes = set()                     # 班次是估計的路線
    stats = {"每站時刻都有": 0, "只有發車時刻、用距離估": 0, "一般班表、用距離估": 0,
             "沒有班表、用估計班距": 0, "假日借用平日": 0}

    for key, route in routes.items():
        stop_ids = [sid for s, sid in route["stops"]]
        trips = daily.get(key, [])
        found = set()                            # (日子類型, 第一站發車分鐘)
        offsets = None
        if trips:
            for times, day in trips:
                found.add((day, times[0][1]))    # 每一班第一站的時刻就是發車時間
            # 每日班表的站數跟市府一樣：用站序對起來，每站 offset 取所有班次的中位數
            usual = statistics.mode([len(times) for times, day in trips])
            if usual == len(stop_ids):
                per_stop = [[] for i in range(usual)]
                for times, day in trips:
                    if len(times) != usual:
                        continue
                    for i in range(usual):
                        per_stop[i].append(times[i][1] - times[0][1])
                offsets = []
                for i in range(usual):
                    t = int(round(statistics.median(per_stop[i])))
                    if offsets and t < offsets[-1]:   # 時間不能倒退
                        t = offsets[-1]
                    offsets.append(t)
                stats["每站時刻都有"] += 1
            else:
                stats["只有發車時刻、用距離估"] += 1
        elif key in schedule_of:
            found = schedule_departures(schedule_of[key])
            if found:
                stats["一般班表、用距離估"] += 1
        if not found:                            # 完全沒有班表：用估計的班距，平日、假日都一樣
            stats["沒有班表、用估計班距"] += 1
            estimated_routes.add(route_id(key[0], key[1]))
            for day in ("weekday", "holiday"):
                for t in range(EST_FIRST, EST_LAST + 1, EST_HEADWAY):
                    found.add((day, t))
        if offsets is None:
            offsets = distance_offsets(stop_ids, stops)
        # 還沒抓過假日的每日班表：假日先用平日的班次
        if not has_holiday and not any(day == "holiday" for day, t in found):
            stats["假日借用平日"] += 1
            for day, t in list(found):
                found.add(("holiday", t))
        rid = route_id(key[0], key[1])
        offsets_of[rid] = offsets
        for day, t in sorted(found):
            departures.append((rid, day, t))
    return offsets_of, departures, estimated_routes, stats


# ---------------------------------------------------------------
# 路線形狀
# ---------------------------------------------------------------

def parse_wkt(text):
    """WKT 字串（LINESTRING(120.68 24.13, …)）→ [(lat, lon), …]。注意 WKT 是經度在前。"""
    numbers = re.findall(r"-?\d+(?:\.\d+)?", text or "")
    return [(float(numbers[i + 1]), float(numbers[i])) for i in range(0, len(numbers) - 1, 2)]


def build_shapes(shape_items, kept_routes):
    """路線形狀，用路線名稱＋方向對到我們的路線。"""
    by_key = {}
    for item in shape_items:
        points = parse_wkt(item.get("Geometry"))
        if len(points) < 2:
            continue
        name = zh(item.get("SubRouteName")) or zh(item.get("RouteName"))
        by_key.setdefault(route_id(name, item.get("Direction", 0)), points)
    rows = []
    for rid in kept_routes:
        for seq, (lat, lon) in enumerate(by_key.get(rid, [])):
            rows.append((rid, seq, "%.6f" % lat, "%.6f" % lon))
    return rows


# ---------------------------------------------------------------
# 主程式
# ---------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description="原始資料 → data/csv/ 的交通 CSV")
    parser.add_argument("--raw", default=str(ROOT / "data" / "raw"), help="原始資料的資料夾（底下有 tdx/、taichung/）")
    parser.add_argument("--out", default=str(ROOT / "data" / "csv"), help="CSV 要寫到哪個資料夾")
    args = parser.parse_args()
    raw_dir, out_dir = Path(args.raw), Path(args.out)
    tdx_dir = raw_dir / "tdx"
    out_dir.mkdir(parents=True, exist_ok=True)

    print("讀原始資料：")
    stops, routes = load_gov_routes(raw_dir / "taichung" / "bus_stops_details.csv")
    print("  市府站牌資料：" + str(len(routes)) + " 條路線方向、" + str(len(stops)) + " 個站牌")
    routes = {k: r for k, r in routes.items() if len(r["stops"]) >= 2}   # 少於 2 站的沒辦法搭
    daily, has_holiday = load_daily(tdx_dir)
    schedule = load_json(tdx_dir / "bus_schedule.json")
    shape_items = load_json(tdx_dir / "bus_shape.json")
    bikes = load_json(tdx_dir / "bike_station.json")

    offsets_of, departures, estimated_routes, stats = build_timetable(routes, stops, daily, schedule, has_holiday)
    kept = sorted(offsets_of)                    # 有班次、要寫出去的路線

    print("寫 CSV：")
    route_rows, route_stop_rows, used_stops = [], [], set()
    for key, route in routes.items():
        rid = route_id(key[0], key[1])
        if rid not in offsets_of:
            continue
        route_rows.append((rid, key[0] + " 往" + route["toward"], 1 if rid in estimated_routes else 0))
        for i, (seq, sid) in enumerate(route["stops"]):
            route_stop_rows.append((rid, i, sid, offsets_of[rid][i]))
            used_stops.add(sid)
    write_csv(out_dir / "stops.csv", ["id", "name", "lat", "lon"],
              [(sid, stops[sid][0], "%.6f" % stops[sid][1], "%.6f" % stops[sid][2]) for sid in sorted(used_stops)])
    write_csv(out_dir / "routes.csv", ["id", "name", "estimated"], sorted(route_rows))
    write_csv(out_dir / "route_stops.csv", ["route_id", "seq", "stop_id", "offset"], sorted(route_stop_rows))
    write_csv(out_dir / "departures.csv", ["route_id", "day_type", "time"],
              [(rid, day, to_clock(t)) for rid, day, t in departures])
    bike_rows = []
    for b in bikes:
        pos = b.get("StationPosition") or {}
        if pos.get("PositionLat") is None or pos.get("PositionLon") is None:
            continue
        bike_rows.append((b["StationUID"], zh(b.get("StationName")),
                          "%.6f" % pos["PositionLat"], "%.6f" % pos["PositionLon"]))
    write_csv(out_dir / "bike_stations.csv", ["id", "name", "lat", "lon"], sorted(bike_rows))
    shape_rows = build_shapes(shape_items, kept)
    write_csv(out_dir / "shapes.csv", ["route_id", "seq", "lat", "lon"], shape_rows)

    print("檢查（路線方向數）：")
    for name, count in stats.items():
        print("  " + name + "：" + str(count))
    print("  沒有路線形狀：" + str(len(set(kept) - {row[0] for row in shape_rows})))


if __name__ == "__main__":
    main()
