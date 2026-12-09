// console 的輸入流程。改自 A 的輸入程式，問完把答案填進 TripRequest 和 Settings。
// 跟 A 的版本不一樣的地方：
//   - 沒有捷運、台鐵、路線偏好（計劃書 11/23 拿掉了），交通只問公車和 YouBike。
//   - MBTI 可以不填（計劃書的輸入只有起點、日期、時間是必填）。
//   - 地點從 DataStore 找，回傳地點編號；景點不再寫死在程式裡。
//     常用地點就是 origins.csv 的地點（臺中車站、高鐵臺中站……）。
//   - 一定要去、不想去的地點在這裡就可以先填。

#include "input.h"

#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <vector>
#include "recommend/recommender.h"

using namespace std;

// 7 類興趣的名稱，順序跟 types.h 一樣（計劃書 4-6）
static const char* CATEGORY_NAMES[7] = {
    "藝文展覽與建築美學", "在地美食與夜市小吃", "文創聚落與手作體驗", "山林自然與海景夕陽",
    "百貨購物與商圈逛街", "單車騎行與動態體驗", "慢活放空與溫泉療癒",
};

// ===============================================================
// 小工具
// 有 static 的只在這個檔案用；沒有 static 的在 input.h 有寫什麼時候用。
// ===============================================================
string trim(const string& text) {
    size_t a = text.find_first_not_of(" \t\r\n");
    if (a == string::npos) return "";
    size_t b = text.find_last_not_of(" \t\r\n");
    return text.substr(a, b - a + 1);
}

// 英文字母全部轉大寫（中文不會變）。
// 什麼時候用：比對不分大小寫的輸入，例如 MBTI 打 intj、吃飯打 Off。
static string toUpper(string text) {
    for (char& ch : text) ch = (char)toupper((unsigned char)ch);
    return text;
}

// 整串都是數字才回傳 true（空字串、負號、小數點都算 false）。
// 什麼時候用：呼叫 stoi 之前先檢查，避免使用者亂打字讓 stoi 丟例外；
// 也用來分辨使用者打的是「編號」還是「地點名稱」。
static bool allDigits(const string& text) {
    if (text.empty()) return false;
    for (char ch : text) {
        if (!isdigit((unsigned char)ch)) return false;
    }
    return true;
}

// 讀一行，順便 trim。讀不到（Ctrl+D）回傳 false
// 什麼時候用：這個檔案裡每次要讀使用者輸入都用它，不要直接 getline。
// 回傳 false 時要一路往上回傳 false，讓 askTrip / editSettings 結束。
static bool readLine(string& line) {
    if (!getline(cin, line)) return false;
    line = trim(line);
    return true;
}

// 把「1 2」或「2,4,7」切成數字，不是數字的字會被略過。
// 什麼時候用：一題可以勾好幾個編號的時候（興趣類別、交通方式）。
// 不會檢查範圍，拿到之後要自己看編號合不合理。
static vector<int> readNumbers(string line) {
    for (char& ch : line) {
        if (ch == ',') ch = ' ';
    }
    vector<int> numbers;
    stringstream ss(line);
    string word;
    while (ss >> word) {
        if (allDigits(word)) numbers.push_back(stoi(word));
    }
    return numbers;
}

int parseTimeToMinutes(const string& hhmm) {
    size_t colon = hhmm.find(':');
    if (colon == string::npos) return -1;
    try {
        int h = stoi(hhmm.substr(0, colon));
        int m = stoi(hhmm.substr(colon + 1));
        if (h < 0 || h > 29 || m < 0 || m >= 60) return -1;
        return h * 60 + m;
    } catch (...) {
        return -1;
    }
}

string formatMinutes(int minutes) {
    ostringstream out;
    out << setw(2) << setfill('0') << (minutes / 60) % 24 << ":" << setw(2) << setfill('0') << minutes % 60;
    return out.str();
}

string formatDuration(int minutes) {
    int h = minutes / 60, m = minutes % 60;
    ostringstream out;
    if (h > 0 && m > 0) out << h << " 小時 " << m << " 分鐘";
    else if (h > 0) out << h << " 小時";
    else out << m << " 分鐘";
    return out.str();
}

string dayName(int weekday) {
    static const char* names[7] = {"週日", "週一", "週二", "週三", "週四", "週五", "週六"};
    return (weekday >= 0 && weekday <= 6) ? names[weekday] : "未知";
}

bool parseDateInput(const string& raw, string& dateText, int& weekday) {
    string text = trim(raw);
    if (text.empty()) return false;

    // 只打一個數字 0～6：直接當星期幾
    if (text.size() == 1 && isdigit((unsigned char)text[0])) {
        int d = text[0] - '0';
        if (d > 6) return false;
        weekday = d;
        dateText = "某個" + dayName(d);
        return true;
    }

    // YYYY-MM-DD 或 YYYY/MM/DD
    int y = 0, m = 0, d = 0;
    char sep1 = 0, sep2 = 0;
    stringstream ss(text);
    if (!(ss >> y >> sep1 >> m >> sep2 >> d)) return false;
    if ((sep1 != '-' && sep1 != '/') || (sep2 != '-' && sep2 != '/')) return false;
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1900) return false;

    // Sakamoto 算法：從年月日算星期幾（0 是星期日）
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int yy = (m < 3) ? y - 1 : y;
    weekday = (yy + yy / 4 - yy / 100 + yy / 400 + t[m - 1] + d) % 7;

    ostringstream out;
    out << setw(4) << setfill('0') << y << "-" << setw(2) << setfill('0') << m << "-" << setw(2)
        << setfill('0') << d;
    dateText = out.str();
    return true;
}

// ===============================================================
// 找地點
// ===============================================================

// 用關鍵字找一個地點。好幾個符合時讓使用者選。找不到或沒選回傳 -1
// 什麼時候用：手上已經有一個名稱（使用者打的字），要換成地點編號。
// 它只問一次，不會重問；要「一直問到有答案」用 promptPlace。外面的檔案用 findPlace。
static int pickByKeyword(const DataStore& data, const string& keyword) {
    vector<int> hits = data.searchByName(keyword);
    for (int id : hits) {
        if (data.place(id).name == keyword) return id;      // 名字完全一樣就直接用
    }
    if (hits.empty()) {
        cout << "找不到「" << keyword << "」，請換個關鍵字。\n";
        return -1;
    }
    if (hits.size() == 1) return hits[0];

    if (hits.size() > 10) hits.resize(10);
    cout << "「" << keyword << "」有好幾個：\n";
    for (size_t i = 0; i < hits.size(); i++) {
        cout << "  " << i + 1 << ". " << data.place(hits[i]).name << "\n";
    }
    cout << "請選一個（打編號，直接按 Enter 重新輸入）：";
    string line;
    if (!readLine(line) || !allDigits(line)) return -1;
    int k = stoi(line);
    if (k < 1 || k > (int)hits.size()) return -1;
    return hits[k - 1];
}

// 問一個地點。required 是 false 時按 Enter 回傳 -1（emptyMeaning 是不填的意思）。
// 讀不到輸入回傳 -2
// 什麼時候用：要問「一個」地點，而且可以從常用地點選的時候（起點、終點）。
// 會一直問到拿到答案；呼叫完要先檢查 -2，再把結果存起來。
static int promptPlace(const DataStore& data, const string& title, bool required, const string& emptyMeaning) {
    // 常用地點：origins.csv 讀進來的地點（不是景點的，例如臺中車站、高鐵臺中站）
    vector<int> common;
    for (const Place& p : data.places()) {
        if (!p.isSpot) common.push_back(p.id);
    }

    while (true) {
        cout << "\n[" << title << "]";
        if (!common.empty()) {
            cout << " 常用地點：\n";
            for (size_t i = 0; i < common.size(); i++) {
                cout << "  " << i + 1 << ". " << data.place(common[i]).name << "\n";
            }
            cout << "請輸入編號或地點名稱";
        } else {
            cout << "\n請輸入地點名稱";
        }
        cout << (required ? "（必填）：" : "，或直接按 Enter（" + emptyMeaning + "）：");

        string line;
        if (!readLine(line)) return -2;
        if (line.empty()) {
            if (!required) return -1;
            cout << "這一項是必填。\n";
            continue;
        }
        if (allDigits(line) && !common.empty()) {
            int k = stoi(line);
            if (k >= 1 && k <= (int)common.size()) return common[k - 1];
            cout << "沒有編號 " << k << "。\n";
            continue;
        }
        int id = pickByKeyword(data, line);
        if (id >= 0) return id;
    }
}

// 問一串地點（一定要去、不想去），用逗號隔開。最多 limit 個，-1 是不限
// 什麼時候用：要一次問好幾個「景點」，結果放進 set 的時候。
// 只收景點（isSpot），車站這類常用地點會被擋掉；找不到的名字跳過，不會重問。
// 加進 out 時不會清掉原本的內容。
static bool promptPlaceList(const DataStore& data, const string& title, int limit, set<int>& out) {
    cout << "\n" << title << "（地點名稱，用逗號隔開";
    if (limit >= 0) cout << "，最多 " << limit << " 個";
    cout << "；直接按 Enter 跳過）：";
    string line;
    if (!readLine(line)) return false;
    for (char& ch : line) {
        if (ch == ',') ch = '\n';
    }
    stringstream ss(line);
    string name;
    while (getline(ss, name)) {
        name = trim(name);
        if (name.empty()) continue;
        if (limit >= 0 && (int)out.size() >= limit) {
            cout << "已經 " << limit << " 個了，「" << name << "」沒有加入。\n";
            continue;
        }
        int id = pickByKeyword(data, name);
        if (id < 0) continue;
        if (!data.place(id).isSpot) {
            cout << "「" << data.place(id).name << "」不是景點，只能當起點或終點。\n";
            continue;
        }
        out.insert(id);
    }
    return true;
}

// ===============================================================
// 各段的問題
// ===============================================================

// MBTI：可以不填。回傳 false 表示讀不到輸入
// 什麼時候用：第一次問（askTrip）和 s 指令改 MBTI（editSettings），question 換不同的提示。
// 存進去的一定是大寫的 16 型之一，或空字串。
static bool promptMbti(const string& question, string& out) {
    while (true) {
        cout << question;
        string line;
        if (!readLine(line)) return false;
        line = toUpper(line);
        if (line.empty() || !Recommender::mbtiLikes(line).empty()) {
            out = line;
            return true;
        }
        cout << "不是 16 型之一（例如 INTJ、INFP、ESFP），請重新輸入。\n";
    }
}

// 興趣：先勾類別，再替勾到的類別設強度 1～3。全部沒勾＝7 類都是 0（一樣重要）。
// 什麼時候用：askTrip 和 editSettings 問興趣的時候。要先問完 MBTI，
// 因為它會用 req.mbti 顯示提示。每次呼叫都會先把 interest 清成 0，等於重填。
static bool promptInterest(const TripRequest& req, array<int, 7>& interest) {
    interest.fill(0);
    cout << "\n--- 旅遊興趣（7 類，直接按 Enter 表示不填＝每類一樣重要） ---\n";
    for (int k = 0; k < 7; k++) {
        cout << "  " << k + 1 << ". " << CATEGORY_NAMES[k] << "\n";
    }
    vector<int> likes = Recommender::mbtiLikes(req.mbti);
    if (!likes.empty()) {
        cout << "（提示：" << req.mbti << " 常見的偏好是 ";
        for (size_t i = 0; i < likes.size(); i++) {
            cout << (i ? "、" : "") << likes[i] + 1 << "." << CATEGORY_NAMES[likes[i]];
        }
        cout << "）\n";
    }
    cout << "請輸入想勾的編號（用空白或逗號隔開，例如 1 2 或 2,4,7）：";
    string line;
    if (!readLine(line)) return false;
    for (int k : readNumbers(line)) {
        if (k >= 1 && k <= 7) interest[k - 1] = 2;      // 先給預設強度 2
    }

    bool any = false;
    for (int x : interest) any = any || x > 0;
    if (!any) {
        cout << "沒有勾興趣：7 類都一樣重要。\n";
        return true;
    }

    cout << "請替勾選的類別設定強度（1～3，直接按 Enter 是 2）：\n";
    for (int k = 0; k < 7; k++) {
        if (interest[k] == 0) continue;
        cout << "  [" << CATEGORY_NAMES[k] << "] 強度：";
        if (!readLine(line)) return false;
        if (line.empty()) continue;
        if (allDigits(line) && stoi(line) >= 1 && stoi(line) <= 3) interest[k] = stoi(line);
        else cout << "  要是 1～3，先用 2。\n";
    }
    return true;
}


// 全部的輸入
bool askTrip(const DataStore& data, TripRequest& req, Settings& s) {
    string line;

    cout << "\n================ 1. MBTI（可以不填） ================\n";
    if (!promptMbti("你的 MBTI（例如 INTJ；直接按 Enter 跳過）：", req.mbti)) return false;

    cout << "\n================ 2. 必填 ================\n";
    req.startPlace = promptPlace(data, "起點", true, "");
    if (req.startPlace == -2) return false;

    while (true) {
        cout << "旅遊日期（2026-12-19，或直接打星期 0～6，0 是星期日）：";
        if (!readLine(line)) return false;
        string dateText;
        if (parseDateInput(line, dateText, req.weekday)) {
            req.isHoliday = (req.weekday == 0 || req.weekday == 6);   // 週末用假日班表（國定假日還沒處理）
            cout << "→ " << dateText << "（" << dayName(req.weekday) << (req.isHoliday ? "，假日班表" : "，平日班表") << "）\n";
            break;
        }
        cout << "日期看不懂，例如 2026-12-19 或 6。\n";
    }

    while (true) {
        cout << "出發時間和結束時間（例如 09:00 21:00）：";
        if (!readLine(line)) return false;
        stringstream ss(line);
        string a, b;
        if (ss >> a >> b) {
            int start = parseTimeToMinutes(a), end = parseTimeToMinutes(b);
            if (start >= 0 && end > start) {
                req.startMin = start;
                req.endMin = end;
                break;
            }
        }
        cout << "時間看不懂，例如 09:00 21:00（結束要比出發晚）。\n";
    }

    cout << "\n================ 3. 可以不填 ================\n";
    if (!promptInterest(req, req.interest)) return false;

    req.endPlace = promptPlace(data, "終點", false, "結束在最後一站");
    if (req.endPlace == -2) return false;

    cout << "\n預算（元，直接按 Enter 表示不限）：";
    if (!readLine(line)) return false;
    req.budget = -1;
    if (allDigits(line)) req.budget = stoi(line);
    else if (!line.empty()) cout << "看不懂，當作不限。\n";

    cout << "\n可以搭的交通（1 = 公車、2 = YouBike，用空白或逗號隔開；直接按 Enter 是全部可以，走路一律可以）：";
    if (!readLine(line)) return false;
    if (!line.empty()) {
        vector<int> picked = readNumbers(line);
        req.allowBus = find(picked.begin(), picked.end(), 1) != picked.end();
        req.allowBike = find(picked.begin(), picked.end(), 2) != picked.end();
    }

    if (!promptPlaceList(data, "一定要去的地點", s.maxMustGo, req.mustGo)) return false;
    if (!promptPlaceList(data, "不想去的地點", -1, req.dontGo)) return false;
    for (int id : req.mustGo) req.dontGo.erase(id);     // 兩邊都填的話，當作一定要去

    cout << "\n================ 4. 微調設定 ================\n";
    cout << "步調（1 = 悠閒 ×1.25、2 = 普通、3 = 緊湊 ×0.75，直接按 Enter 是普通）：";
    if (!readLine(line)) return false;
    s.paceFactor = (line == "1") ? 1.25 : (line == "3") ? 0.75 : 1.0;

    cout << "用餐（午餐 " << formatMinutes(s.lunchFrom) << "～" << formatMinutes(s.lunchTo) << "、晚餐 "
         << formatMinutes(s.dinnerFrom) << "～" << formatMinutes(s.dinnerTo)
         << "；直接按 Enter 照這樣排，打 off 不排吃飯）：";
    if (!readLine(line)) return false;
    s.ignoreMeal = (toUpper(line) == "OFF");
    return true;
}

void printTrip(const DataStore& data, const TripRequest& req, const Settings& s) {
    auto name = [&](int id) { return id < 0 ? string("（沒有）") : data.place(id).name; };

    cout << "\n==================== 你的輸入 ====================\n";
    cout << "MBTI：" << (req.mbti.empty() ? "（沒填）" : req.mbti);
    cout << "\n日期：" << dayName(req.weekday) << (req.isHoliday ? "（假日班表）" : "（平日班表）")
         << "　時間：" << formatMinutes(req.startMin) << "～" << formatMinutes(req.endMin)
         << "（" << formatDuration(req.endMin - req.startMin) << "）\n";
    cout << "起點：" << name(req.startPlace)
         << "　終點：" << (req.endPlace < 0 ? "結束在最後一站" : name(req.endPlace)) << "\n";

    cout << "興趣：";
    bool any = false;
    for (int k = 0; k < 7; k++) {
        if (req.interest[k] == 0) continue;
        cout << (any ? "、" : "") << CATEGORY_NAMES[k] << " " << req.interest[k];
        any = true;
    }
    cout << (any ? "" : "沒填（每類一樣重要）") << "\n";

    cout << "預算：" << (req.budget < 0 ? "不限" : to_string(req.budget) + " 元") << "　交通：";
    if (req.allowBus) cout << "公車／";
    if (req.allowBike) cout << "YouBike／";
    cout << "步行\n";
    cout << "步調：×" << s.paceFactor << "　吃飯：" << (s.ignoreMeal ? "不排" : "照用餐時段排") << "\n";

    cout << "一定要去：";
    for (int id : req.mustGo) cout << " " << name(id);
    cout << (req.mustGo.empty() ? " 無" : "") << "\n不想去：";
    for (int id : req.dontGo) cout << " " << name(id);
    cout << (req.dontGo.empty() ? " 無" : "") << "\n";
}

// ===============================================================
// 改設定（console 的 s 指令）：一次改一項，直接按 Enter 結束。日期和起點不能改
// ===============================================================
bool editSettings(const DataStore& data, TripRequest& req, Settings& s) {
    string line;
    while (true) {
        printTrip(data, req, s);
        cout << "\n要改哪一項？ 1 時間  2 興趣  3 MBTI  4 終點  5 預算  6 交通  7 步調  8 吃飯"
                "（日期和起點不能改；直接按 Enter 改完了）：";
        if (!readLine(line)) return false;
        if (line.empty()) return true;

        if (line == "1") {                           // 出發、結束時間
            cout << "出發時間和結束時間（例如 09:00 21:00）：";
            if (!readLine(line)) return false;
            stringstream ss(line);
            string a, b;
            int start = -1, end = -1;
            if (ss >> a >> b) {
                start = parseTimeToMinutes(a);
                end = parseTimeToMinutes(b);
            }
            if (start >= 0 && end > start) {
                req.startMin = start;
                req.endMin = end;
            } else {
                cout << "時間看不懂，沒有改。\n";
            }
        } else if (line == "2") {                    // 興趣
            if (!promptInterest(req, req.interest)) return false;
        } else if (line == "3") {                    // MBTI
            if (!promptMbti("你的 MBTI（直接按 Enter 是不填）：", req.mbti)) return false;
        } else if (line == "4") {                    // 終點
            int id = promptPlace(data, "終點", false, "結束在最後一站");
            if (id == -2) return false;
            req.endPlace = id;
        } else if (line == "5") {                    // 預算
            cout << "預算（元，直接按 Enter 表示不限）：";
            if (!readLine(line)) return false;
            req.budget = allDigits(line) ? stoi(line) : -1;
            s.ignoreBudget = false;                  // 重新設了預算，就重新檢查
        } else if (line == "6") {                    // 交通
            cout << "可以搭的交通（1 = 公車、2 = YouBike；直接按 Enter 是全部可以）：";
            if (!readLine(line)) return false;
            vector<int> picked = readNumbers(line);
            req.allowBus = line.empty() || find(picked.begin(), picked.end(), 1) != picked.end();
            req.allowBike = line.empty() || find(picked.begin(), picked.end(), 2) != picked.end();
        } else if (line == "7") {                    // 步調
            cout << "步調（1 = 悠閒 ×1.25、2 = 普通、3 = 緊湊 ×0.75）：";
            if (!readLine(line)) return false;
            s.paceFactor = (line == "1") ? 1.25 : (line == "3") ? 0.75 : 1.0;
        } else if (line == "8") {                    // 吃飯
            cout << "要排吃飯時間嗎？（y 要、n 不要）：";
            if (!readLine(line)) return false;
            s.ignoreMeal = (line == "n" || line == "N");
        } else {
            cout << "沒有這一項。\n";
        }
    }
}

string categoryName(int k) {
    return (k >= 0 && k < 7) ? CATEGORY_NAMES[k] : "";
}

int findPlace(const DataStore& data, const string& keyword) {
    return pickByKeyword(data, keyword);
}
