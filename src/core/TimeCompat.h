#pragma once
#include <ctime>

#ifdef _WIN32
namespace summit {
// Windows has no times before 1970. The calendar repeats every 400 years.
constexpr std::time_t kCalendarCycle = 12622780800;
inline std::tm* localtime_r(const std::time_t* time, std::tm* result)
{
    if (*time >= 0) return localtime_s(result, time) ? nullptr : result;
    const std::time_t later = *time + kCalendarCycle;
    if (later < 0 || localtime_s(result, &later)) return nullptr;
    result->tm_year -= 400;
    return result;
}
inline std::tm* gmtime_r(const std::time_t* time, std::tm* result)
{
    if (*time >= 0) return gmtime_s(result, time) ? nullptr : result;
    const std::time_t later = *time + kCalendarCycle;
    if (later < 0 || gmtime_s(result, &later)) return nullptr;
    result->tm_year -= 400;
    return result;
}
}
#endif
