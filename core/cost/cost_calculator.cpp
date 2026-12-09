#include "cost/cost_calculator.h"
using namespace std;

// 票價表還沒做（2026-12-09 決定先不做）：
// 公車車資一律先算 0 元，行程的車資小計也會是 0。
// 之後要做的話，只要改 loadFares 和 rideFare 這兩個函式，其他地方都不用動。
// 台中市區公車的規則：8 公里內全票 20 元，超過的是 2.431 × 公里 × 1.05（營業稅），四捨五入。

bool CostCalculator::loadFares(const string& csvDir) {
    // 還沒有票價表，什麼都不讀，當作成功
    return true;
}

int CostCalculator::rideFare(int lineId, int fromStop, int toStop) const {
    // 還沒有票價表：每一段都先算 0 元
    return 0;
}

void CostCalculator::fillCosts(Itinerary& it, const DataStore& data, const Settings& s) const {
    it.fareTotal = 0;                                // 車資小計，先歸零
    it.ticketTotal = 0;                              // 門票小計
    it.mealTotal = 0;                                // 餐費小計

    for (int i = 0; i < (int)it.legs.size(); i++) {  // 每一段交通
        it.fareTotal += it.legs[i].fare;             // 加上這段的車資
    }
    for (int i = 0; i < (int)it.stops.size(); i++) { // 每一站
        const ItineraryStop& stop = it.stops[i];     // 這一站
        if (stop.kind == ItineraryStop::Spot) {      // 景點：加門票
            it.ticketTotal += data.place(stop.placeId).ticket;
        } else if (stop.kind == ItineraryStop::Meal) {   // 吃飯：加一餐的錢
            it.mealTotal += s.lunchCost;
        }
    }
}
