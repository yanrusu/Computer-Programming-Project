#include "data/data_store.h"

#include <fstream>   // ifstream：讀檔
#include <map>       // map：欄位名稱 → 第幾格
#include <sstream>   // stringstream：切一行
using namespace std;

// ===============================================================
// 讀檔用的小工具（static：只有這個檔案用得到）
// ===============================================================

// 一行用 sep 切成一格一格，例如 "a,b,c" → {"a", "b", "c"}
static vector<string> split(const string& line, char sep) {
    vector<string> cells;                            // 切好的每一格
    string cell;                                     // 正在讀的這一格
    stringstream ss(line);                           // 把一行字當成輸入來讀
    while (getline(ss, cell, sep)) {                 // 讀到 sep 就停，得到一格
        cells.push_back(cell);                       // 收起來
    }
    return cells;                                    // 回傳
}

// "09:30" → 570。看不懂回傳 -1
static int toMinutes(const string& text) {
    size_t colon = text.find(':');                   // 冒號在哪裡
    if (colon == string::npos) {                     // 沒有冒號
        return -1;                                   // 看不懂
    }
    int hour = stoi(text.substr(0, colon));          // 冒號前面是幾點（看不懂的話 stoi 會丟例外，外面接）
    int minute = stoi(text.substr(colon + 1));       // 冒號後面是幾分
    return hour * 60 + minute;                       // 換成分鐘
}

// 一天的開放時間，例如 "09:00-17:00" → open = 540、close = 1020。
// "closed" 是公休：open、close 都是 -1。
// 過午夜的（"17:00-01:00"）關門時間加 24 小時，變成 1500，D1 才比得了大小。
// 回傳：看得懂是 true
static bool parseHours(const string& text, int& open, int& close) {
    if (text == "closed") {                          // 公休
        open = -1;                                   // 沒開
        close = -1;                                  // 沒開
        return true;                                 // 看得懂
    }
    size_t dash = text.find('-');                    // 中間的 -
    if (dash == string::npos) {                      // 沒有 -
        return false;                                // 看不懂
    }
    open = toMinutes(text.substr(0, dash));          // - 前面是開門
    close = toMinutes(text.substr(dash + 1));        // - 後面是關門
    if (open < 0 || close < 0) {                     // 其中一個看不懂
        return false;                                // 看不懂
    }
    if (close <= open) {                             // 關門比開門早：過了午夜才關
        close += 24 * 60;                            // 加 24 小時
    }
    return true;                                     // 看得懂
}

// ===============================================================
// 讀檔
// ===============================================================
bool DataStore::loadAll(const string& csvDir) {
    places_.clear();                                 // 之前讀過的先清掉
    error_ = "";                                     // 還沒出錯
    if (!loadPlaces(csvDir + "/places.csv", true)) { // 先讀景點
        return false;                                // 失敗，原因在 error_
    }
    if (!loadPlaces(csvDir + "/origins.csv", false)) {   // 再讀起點用的地點，接在景點後面
        return false;                                // 失敗
    }
    return true;                                     // 都讀到了
}

// 讀一個檔案。欄位照 docs/data_schema.md：
//   places.csv（C 的 Google 試算表匯出）：
//     id,name,lat,lon,categories,mon,tue,wed,thu,fri,sat,sun,stay_minutes,ticket_price,rating
//     categories 是 7 個 1 或 0，用 | 隔開，例如 1|0|0|0|0|0|1
//     mon～sun 是開放時間，例如 09:00-17:00，公休寫 closed
//   origins.csv：id,name,lat,lon（只當起點、終點，全天都可以到）
// 欄位是看第一行的名稱找的，所以欄位順序換了也沒關係。
bool DataStore::loadPlaces(const string& file, bool isSpot) {
    string shortName = file.substr(file.find_last_of('/') + 1);   // 錯誤訊息只寫檔名，例如 places.csv
    ifstream in(file);                               // 打開檔案
    if (!in) {                                       // 打不開
        error_ = "打不開 " + file;                    // 記下原因
        return false;                                // 失敗
    }

    // ---- 第一行是欄位名稱：記下每個名稱在第幾格 ----
    string line;                                     // 讀到的一行
    getline(in, line);                               // 讀第一行
    if (!line.empty() && line.back() == '\r') {      // 有些程式（例如試算表匯出）存的 CSV，每行最後多一個 \r
        line.pop_back();                             // 拿掉
    }
    vector<string> header = split(line, ',');        // 切開
    map<string, int> col;                            // 欄位名稱 → 第幾格
    for (int i = 0; i < (int)header.size(); i++) {   // 每個欄位名稱
        col[header[i]] = i;                          // 記下來
    }

    // 要用到的欄位，少一個就不能讀
    vector<string> need = {"id", "name", "lat", "lon"};
    if (isSpot) {                                    // 景點還要這些
        vector<string> more = {"categories", "sun", "mon", "tue", "wed", "thu", "fri", "sat",
                               "stay_minutes", "ticket_price", "rating"};
        need.insert(need.end(), more.begin(), more.end());   // 接在後面
    }
    for (int i = 0; i < (int)need.size(); i++) {     // 每個要用的欄位
        if (col.count(need[i]) == 0) {               // 第一行沒有這個名稱
            error_ = shortName + " 缺少欄位 " + need[i];   // 記下原因
            return false;                            // 失敗
        }
    }

    // ---- 之後每一行是一個地點 ----
    // 星期日～六在 CSV 裡的欄位名稱（Place 的陣列是 0 = 星期日）
    const string days[7] = {"sun", "mon", "tue", "wed", "thu", "fri", "sat"};
    int lineNo = 1;                                  // 第幾行，錯誤訊息用
    while (getline(in, line)) {                      // 一行一行讀
        lineNo++;                                    // 行號 + 1
        if (!line.empty() && line.back() == '\r') {  // 同上，拿掉 \r
            line.pop_back();
        }
        if (line.empty()) {                          // 空白行
            continue;                                // 跳過
        }
        string where = shortName + " 第 " + to_string(lineNo) + " 行：";   // 錯誤訊息的開頭
        vector<string> c = split(line, ',');         // 切成一格一格
        if (c.size() < header.size()) {              // 格數不夠
            error_ = where + "格數不對";              // 記下原因
            return false;                            // 失敗
        }

        Place p;                                     // 這一行的地點
        p.isSpot = isSpot;                           // 是不是景點
        p.name = c[col["name"]];                     // 名稱
        try {                                        // stod、stoi 看不懂會丟例外，下面 catch 接
            p.lat = stod(c[col["lat"]]);             // 緯度
            p.lon = stod(c[col["lon"]]);             // 經度
        } catch (...) {
            error_ = where + "lat 或 lon 不是數字";
            return false;
        }

        if (!isSpot) {                               // 起點用的地點：全天都可以到，其他用預設值
            for (int d = 0; d < 7; d++) {
                p.openMin[d] = 0;                    // 0:00 開
                p.closeMin[d] = 24 * 60;             // 24:00 關
            }
        } else {                                     // 景點：還有類別、開放時間、停留、門票、評分
            vector<string> flags = split(c[col["categories"]], '|');   // 1|0|0|0|0|0|1 → 7 格
            if (flags.size() != 7) {                 // 不是 7 格
                error_ = where + "categories 要有 7 個 1 或 0";
                return false;
            }
            for (int k = 0; k < 7; k++) {            // 每一類
                p.category[k] = (flags[k] == "1");   // 是 1 就是這一類
            }
            for (int d = 0; d < 7; d++) {            // 星期日～六
                bool ok = false;                     // 這天的開放時間看不看得懂
                try {
                    ok = parseHours(c[col[days[d]]], p.openMin[d], p.closeMin[d]);
                } catch (...) {
                    ok = false;
                }
                if (!ok) {
                    error_ = where + days[d] + " 的開放時間看不懂（要像 09:00-17:00 或 closed）";
                    return false;
                }
            }
            try {
                p.stayMin = stoi(c[col["stay_minutes"]]);   // 建議停留幾分鐘
                p.ticket = stoi(c[col["ticket_price"]]);    // 門票
                p.rating = stod(c[col["rating"]]);          // 評分，可以有小數
            } catch (...) {
                error_ = where + "stay_minutes、ticket_price 或 rating 不是數字";
                return false;
            }
        }

        p.id = (int)places_.size();                  // 編號 = 在陣列裡的位置（CSV 的 ATT001 這種編號程式不用）
        places_.push_back(p);                        // 收起來
    }
    return true;                                     // 這個檔案讀完了
}

const string& DataStore::error() const {
    return error_;
}

const vector<Place>& DataStore::places() const {
    return places_;
}

const Place& DataStore::place(int id) const {
    // 編號就是陣列位置，直接拿出來。
    return places_[id];
}

vector<int> DataStore::searchByName(const string& keyword) const {
    // 名字裡有 keyword 的都回傳。地點才幾百個，一個一個看就夠快了。
    vector<int> answer;
    for (int i = 0; i < (int)places_.size(); i++) {
        if (places_[i].name.find(keyword) != string::npos) {   // 名字裡找得到 keyword
            answer.push_back(i);
        }
    }
    return answer;
}

void DataStore::setPlaces(const vector<Place>& places) {
    places_ = places;
    // 每個地點的 id 改成它在陣列裡的位置
    for (int i = 0; i < (int)places_.size(); i++) {
        places_[i].id = i;
    }
}
