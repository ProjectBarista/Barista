#pragma once

#include <string_view>

namespace barista::drh
{
// The normal session keeps the original port-0 clock on exactly one driver.
// An explicit engine override takes precedence over any UI setting.
enum class TsfMode
{
    Standard,
    PortZero,
    Experimental,
    RegisterOnly,
    FileOnly
};

inline TsfMode SelectTsfMode(std::string_view driver, const char* experimental,
    const char* apClock, const char* file)
{
    if (apClock && std::string_view(apClock) == "1")
        return TsfMode::RegisterOnly;
    if (file && *file)
        return TsfMode::FileOnly;
    if (apClock)
        return TsfMode::Standard;
    if (experimental && std::string_view(experimental) == "1")
        return TsfMode::Experimental;
    return driver == "rtw89_8852be" ? TsfMode::PortZero : TsfMode::Standard;
}
}
