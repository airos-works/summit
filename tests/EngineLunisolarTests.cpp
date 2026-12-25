// Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause

#include "config.h"
#include "IntlLunisolarYear.h"

#include <chrono>
#include <cstdio>

using namespace JSC::Lunisolar;

static bool CheckYears(std::span<const Year> years)
{
    if (years.size() != 201 || fieldsForDay(years, years.front().start - 1))
        return false;
    int next = years.front().start;
    for (unsigned i = 0; i < years.size(); ++i) {
        const auto& row = years[i];
        if (row.start != next || row.leapMonth > 12 || (row.longMonths >> monthCount(row)))
            return false;
        int leapMonths = 0;
        for (int ordinal = 0; ordinal < monthCount(row); ++ordinal) {
            bool leap = isLeapMonth(row, ordinal);
            leapMonths += leap;
            int month = monthForOrdinal(row, ordinal);
            if (month < 0 || month > 11 || ordinalForMonth(row, month, leap) != ordinal
                || next != monthStart(row, ordinal))
                return false;
            for (int day = 1; day <= monthLength(row, ordinal); ++day, ++next) {
                auto result = fieldsForDay(years, next);
                if (!result || result->year != firstYear + static_cast<int>(i)
                    || result->ordinal != ordinal || result->day != day)
                    return false;
            }
        }
        if (next != monthStart(row, monthCount(row)) || leapMonths != (row.leapMonth != 0))
            return false;
    }
    return !fieldsForDay(years, next);
}

static bool Starts(std::span<const Year> years, std::chrono::year_month_day date, int ordinal, int month, bool leap)
{
    auto days = std::chrono::sys_days(date).time_since_epoch().count();
    auto fields = fieldsForDay(years, static_cast<int>(days + 2440588));
    if (!fields || fields->year != static_cast<int>(date.year()) || fields->ordinal != ordinal || fields->day != 1)
        return false;
    auto& row = years[fields->year - firstYear];
    return monthForOrdinal(row, ordinal) == month && isLeapMonth(row, ordinal) == leap;
}

int main()
{
    using namespace std::chrono;
    if (!CheckYears(chinese) || !CheckYears(dangi)) {
        std::fputs("Lunisolar year tables do not round trip\n", stderr);
        return 1;
    }
    // Month numbers and ordinals below use ICU's zero-based convention.
    if (!Starts(chinese, 1987y/July/26, 6, 5, true)
        || !Starts(chinese, 2027y/February/6, 0, 0, false)
        || !Starts(chinese, 2030y/February/3, 0, 0, false)
        || !Starts(dangi, 2027y/February/7, 0, 0, false)
        || !Starts(dangi, 2017y/February/26, 1, 1, false)) {
        std::fputs("Unexpected lunar month start\n", stderr);
        return 1;
    }
    return 0;
}
