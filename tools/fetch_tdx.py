"""下載台中市公車和 YouBike 的原始資料，存到 data/raw/。

    data/raw/taichung/bus_stops_details.csv   市府開放資料：每條路線依序經過的站牌和座標（不用金鑰）
    data/raw/tdx/*.json                        TDX：每日班表、一般班表、路線形狀、YouBike 站

為什麼混著用：2026-11-30 實際抓過，TDX 的台中公車站牌資料（StopOfRoute、Stop）只有幾百筆、
每日班表的站牌編號也是壞的，所以站牌和路線改用市府的資料（見 convert_transit.py）。

用法（在 repo 最外層執行）：
    python3 tools/fetch_tdx.py                       全部抓
    python3 tools/fetch_tdx.py bus_daily_timetable   只抓某幾個（名稱見下面的 ENDPOINTS，市府的是 taichung_stops）

每日班表只給「今天」的：平日跑一次、假日（星期六或日）再跑一次 bus_daily_timetable，假日班表才會有。

需要 repo 最外層的 .env（不進 Git），內容：
    TDX_CLIENT_ID=你的 Client ID
    TDX_CLIENT_SECRET=你的 Client Secret

只用 Python 內建的函式庫，不用另外安裝東西。
抓下來的檔案很大、會變，放 data/raw/（不進 Git）；轉成 CSV 是 convert_transit.py 的事。
"""

import gzip                     # TDX 回傳的資料有壓縮，用它解開
import json                     # 讀寫 JSON
import sys                      # 出錯時結束程式
import time                     # 每次請求之間停一下
import urllib.error             # 網路錯誤
import urllib.parse             # 組網址、表單
import urllib.request           # 發出網路請求
from pathlib import Path        # 處理檔案路徑

ROOT = Path(__file__).resolve().parent.parent    # repo 最外層（這個檔案在 tools/ 裡）
RAW_DIR = ROOT / "data" / "raw" / "tdx"          # 原始資料存這裡
TOKEN_URL = "https://tdx.transportdata.tw/auth/realms/TDXConnect/protocol/openid-connect/token"   # 換權杖的網址
API_BASE = "https://tdx.transportdata.tw/api/basic"   # API 的共同開頭
PAGE_SIZE = 2000                # 一次拿幾筆，資料多的分好幾次拿
WAIT_SECONDS = 2.0              # 每個請求之間停多久，抓太快會被擋（免費會員的次數限制很緊）

# 要抓的 TDX 資料：(存成的檔名, API 路徑)。只有台中市公車和 YouBike，不含捷運和台鐵
ENDPOINTS = [
    ("bus_daily_timetable", "/v2/Bus/DailyTimeTable/City/Taichung"),   # 每日班表：每一班每一站的時刻（大部分路線都有）
    ("bus_schedule", "/v2/Bus/Schedule/City/Taichung"),           # 一般班表：每一班的時刻，或首末班加班距（台中只有少數路線有）
    ("bus_shape", "/v2/Bus/Shape/City/Taichung"),                 # 路線形狀，畫地圖用
    ("bike_station", "/v2/Bike/Station/City/Taichung"),           # YouBike 站
]

# 市府開放資料「臺中市市區公車站牌資料」（data.gov.tw 資料集 81555），不用金鑰
TAICHUNG_STOPS_URL = "https://newdatacenter.taichung.gov.tw/api/v1/no-auth/resource.download?rid=da150269-0aed-48fc-954c-087e100090ec"


def read_env():
    """讀 .env，回傳 {名稱: 值}。"""
    env_path = ROOT / ".env"                                     # .env 在 repo 最外層
    if not env_path.exists():                                    # 沒有這個檔案
        sys.exit("找不到 .env。請在 repo 最外層建立 .env，寫入 TDX_CLIENT_ID 和 TDX_CLIENT_SECRET。")
    env = {}                                                     # 讀到的設定
    for line in env_path.read_text(encoding="utf-8").splitlines():   # 一行一行讀
        line = line.strip()                                      # 去掉前後空白
        if not line or line.startswith("#") or "=" not in line:  # 空行、註解、沒有等號的跳過
            continue
        name, value = line.split("=", 1)                         # 用第一個等號切開
        env[name.strip()] = value.strip().strip('"').strip("'")  # 去掉空白和引號
    for name in ("TDX_CLIENT_ID", "TDX_CLIENT_SECRET"):          # 兩個都要有
        if not env.get(name):                                    # 缺了
            sys.exit(".env 裡缺少 " + name)
    return env


def get_token(client_id, client_secret):
    """用金鑰換權杖（access token）。權杖有效一天，每次執行換一次就好。"""
    form = urllib.parse.urlencode({                              # 表單內容
        "grant_type": "client_credentials",
        "client_id": client_id,
        "client_secret": client_secret,
    }).encode("utf-8")
    request = urllib.request.Request(TOKEN_URL, data=form, headers={   # POST 請求
        "Content-Type": "application/x-www-form-urlencoded",
    })
    try:
        with urllib.request.urlopen(request, timeout=30) as response:   # 送出去
            body = json.loads(response.read().decode("utf-8"))   # 回傳的是 JSON
    except urllib.error.HTTPError as error:                      # 金鑰錯了之類
        sys.exit("換權杖失敗（HTTP " + str(error.code) + "），請檢查 .env 的金鑰")
    return body["access_token"]                                  # 只要權杖


def get_json(path, query, token):
    """抓一頁資料，回傳解開後的 JSON。"""
    url = API_BASE + path + "?" + urllib.parse.urlencode(query)  # 完整網址（$ 會被轉成 %24）
    request = urllib.request.Request(url, headers={
        "Authorization": "Bearer " + token,                      # 帶上權杖
        "Accept-Encoding": "gzip",                               # 要壓縮過的，比較快
    })
    for attempt in range(5):                                     # 失敗最多重試 5 次
        try:
            with urllib.request.urlopen(request, timeout=120) as response:
                raw = response.read()                            # 讀回來的位元組
                if response.headers.get("Content-Encoding") == "gzip":   # 有壓縮
                    raw = gzip.decompress(raw)                   # 解開
                return json.loads(raw.decode("utf-8"))           # 轉成 Python 的 list／dict
        except urllib.error.HTTPError as error:                  # 伺服器回錯誤
            if error.code == 429 and attempt < 4:                # 429 是「抓太快了」
                wait = 10 * (attempt + 1)                        # 一次比一次等更久：10、20、30、40 秒
                print("    抓太快被擋，等 " + str(wait) + " 秒再試……")
                time.sleep(wait)
                continue
            message = error.read().decode("utf-8", "replace")[:200]   # 錯誤訊息的前 200 字
            sys.exit("抓 " + path + " 失敗（HTTP " + str(error.code) + "）：" + message)
        except urllib.error.URLError as error:                   # 連不上
            if attempt < 4:
                time.sleep(3)
                continue
            sys.exit("連不上 TDX：" + str(error.reason))
    sys.exit("抓 " + path + " 失敗")


def download_all(name, path, token):
    """分頁把一個 API 的資料全部抓下來，存成 data/raw/tdx/<name>.json。"""
    items = []                                                   # 全部的資料
    skip = 0                                                     # 跳過前面幾筆
    while True:
        page = get_json(path, {"$format": "JSON", "$top": PAGE_SIZE, "$skip": skip}, token)   # 抓一頁
        items.extend(page)                                       # 接到後面
        time.sleep(WAIT_SECONDS)                                 # 停一下
        if len(page) < PAGE_SIZE:                                # 這頁沒滿，表示抓完了
            break
        skip += PAGE_SIZE                                        # 下一頁
    out = RAW_DIR / (name + ".json")                             # 要存的檔案
    if name == "bus_daily_timetable" and items:                  # 每日班表只有「今天」，檔名加上日期，平日、假日各抓一次才會都有
        out = RAW_DIR / (name + "_" + items[0].get("BusDate", "")[:10] + ".json")
    out.write_text(json.dumps(items, ensure_ascii=False), encoding="utf-8")   # 存起來（中文不轉成 \u）
    print("  " + name + "：" + str(len(items)) + " 筆 → " + str(out.relative_to(ROOT)))


def download_taichung_stops():
    """下載市府的公車站牌資料（CSV），存成 data/raw/taichung/bus_stops_details.csv。"""
    out_dir = ROOT / "data" / "raw" / "taichung"                 # 存這裡
    out_dir.mkdir(parents=True, exist_ok=True)                   # 資料夾不存在就建
    try:
        with urllib.request.urlopen(TAICHUNG_STOPS_URL, timeout=120) as response:
            body = response.read()                               # 整個檔案
    except urllib.error.URLError as error:                       # 連不上或伺服器出錯
        sys.exit("抓市府站牌資料失敗：" + str(error))
    out = out_dir / "bus_stops_details.csv"
    out.write_bytes(body)                                        # 原封不動存起來
    print("  taichung_stops：" + str(len(body) // 1024) + " KB → " + str(out.relative_to(ROOT)))


def main():
    wanted = sys.argv[1:]                                        # 指令後面有寫名稱的話，只抓那幾個
    print("下載：")
    if not wanted or "taichung_stops" in wanted:                 # 市府的站牌資料，不用金鑰
        download_taichung_stops()
    if wanted and not any(name in wanted for name, path in ENDPOINTS):   # 只要市府的，就不用換權杖
        return
    env = read_env()                                             # 讀金鑰
    RAW_DIR.mkdir(parents=True, exist_ok=True)                   # 資料夾不存在就建
    token = get_token(env["TDX_CLIENT_ID"], env["TDX_CLIENT_SECRET"])
    for name, path in ENDPOINTS:                                 # 每個 API 抓一次
        if wanted and name not in wanted:                        # 沒指定到的跳過
            continue
        download_all(name, path, token)
        time.sleep(WAIT_SECONDS)                                 # API 和 API 之間也停一下
    print("完成。下一步：python3 tools/convert_transit.py")


if __name__ == "__main__":
    main()
