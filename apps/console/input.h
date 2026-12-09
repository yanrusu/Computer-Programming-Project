#pragma once
// console 的輸入流程：一題一題問使用者，填好 TripRequest 和 Settings。
// 改自 A 寫的輸入程式（MBTI、日期換星期、興趣強度、常用地點），
// 拿掉了計劃書沒有的捷運、台鐵、路線偏好。
//
// 只讀地點資料（用名字找地點），不做計算。

#include <string>
#include "data/data_store.h"
#include "data/types.h"

// 問完全部的輸入。回傳 false 表示輸入中途結束了（例如 Ctrl+D）
bool askTrip(const DataStore& data, TripRequest& req, Settings& s);

// 印出目前的輸入，讓使用者確認
void printTrip(const DataStore& data, const TripRequest& req, const Settings& s);

// 改設定（console 的 s 指令）：列出目前的輸入，一次改一項。日期和起點不能改。
// 回傳 false 表示輸入中途結束了
bool editSettings(const DataStore& data, TripRequest& req, Settings& s);

// 用名字找一個地點，好幾個符合時讓使用者選。找不到回傳 -1
// 什麼時候用：使用者打的是地點名稱、要換成地點編號的時候（例如 console 指令後面接的地點）。
// 名字完全一樣會直接選，所以也可以用在程式裡已經知道全名的情況。
int findPlace(const DataStore& data, const std::string& keyword);

// 第 k 類興趣的名稱（0～6），超出範圍回傳空字串
// 什麼時候用：要把興趣類別的編號印成文字的時候，不要自己再寫一份名稱表。
std::string categoryName(int k);

// ---- 小工具，console 其他地方也會用到 ----

// 去掉前後空白。
// 什麼時候用：拿到使用者打的一行字、要比對或轉數字之前（getline 讀進來常帶空白或 \r）。
std::string trim(const std::string& text);

// "09:30" → 570（從半夜 0 點算起的分鐘）。看不懂回傳 -1。小時可以到 29（跨夜用）。
// 什麼時候用：使用者打的時間要存進 TripRequest（startMin、endMin）之前。
int parseTimeToMinutes(const std::string& hhmm);

// 570 → "09:30"。超過 24 小時會繞回去（1530 → "01:30"）。
// 什麼時候用：要把某個「時刻」印給人看，例如行程表每一站的到達、出發時間。
std::string formatMinutes(int minutes);

// 90 → "1 小時 30 分鐘"。
// 什麼時候用：要印的是「一段時間有多長」而不是時刻，例如總共要多久、還剩多少時間。
// 跟 formatMinutes 的分別：09:30 是幾點，formatDuration 是多久。
std::string formatDuration(int minutes);

// 0 → "週日"。超出 0～6 回傳 "未知"。
// 什麼時候用：要把 weekday 印出來（確認輸入、顯示是平日還是假日班表）。
std::string dayName(int weekday);

// "2026-11-22"、"2026/11/22" 或 "0"～"6" → 星期幾（0 是星期日），
// dateText 是整理好的日期文字（只打星期時是「某個週六」）。看不懂回傳 false。
// 什麼時候用：問旅遊日期的時候。班表只看星期幾，所以使用者只打數字也可以。
bool parseDateInput(const std::string& raw, std::string& dateText, int& weekday);
