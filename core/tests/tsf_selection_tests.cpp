#include "drh/tsf_selection.h"

#include <cstdlib>
#include <iostream>

using namespace barista::drh;

namespace
{
void Check(TsfMode actual, TsfMode expected)
{
    if (actual != expected)
    {
        std::cerr << "Incorrect media clock selection\n";
        std::exit(1);
    }
}
}

int main()
{
    for (const auto* driver : {"rtw89_8922ae_git", "rtw89_8852be_git", "rtw89_8852bu",
        "rtw88_8821au", "mt76x2u", "iwlwifi", "unknown", ""})
    {
        Check(SelectTsfMode(driver, nullptr, nullptr, nullptr), TsfMode::Standard);
        Check(SelectTsfMode(driver, "0", nullptr, nullptr), TsfMode::Standard);
        Check(SelectTsfMode(driver, "true", nullptr, nullptr), TsfMode::Standard);
        Check(SelectTsfMode(driver, "1", nullptr, nullptr), TsfMode::Experimental);
    }
    constexpr auto driver = "rtw89_8852be";
    Check(SelectTsfMode(driver, nullptr, nullptr, nullptr), TsfMode::PortZero);
    Check(SelectTsfMode(driver, "0", nullptr, ""), TsfMode::PortZero);
    Check(SelectTsfMode(driver, "1", nullptr, nullptr), TsfMode::Experimental);
    for (const auto* option : {"0", "1"})
    {
        Check(SelectTsfMode(driver, option, "0", nullptr), TsfMode::Standard);
        Check(SelectTsfMode(driver, option, "1", nullptr), TsfMode::RegisterOnly);
        Check(SelectTsfMode(driver, option, nullptr, "/test/tsf"), TsfMode::FileOnly);
    }
}
