#pragma once
#include <ctime>

#ifdef _WIN32
namespace summit {
inline std::tm* localtime_r(const std::time_t* time, std::tm* result)
{
    return localtime_s(result, time) ? nullptr : result;
}
inline std::tm* gmtime_r(const std::time_t* time, std::tm* result)
{
    return gmtime_s(result, time) ? nullptr : result;
}
}
#endif
