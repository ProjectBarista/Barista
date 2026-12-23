#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string_view>

namespace barista::drh
{
enum class Rtw89Mac { Ax, Be };

// Match the bound driver, never an advertised Wi-Fi standard or a vendor
// prefix. In particular, the BE suffix on 8852BE does not mean a BE MAC.
inline std::optional<Rtw89Mac> Rtw89MacForDriver(std::string_view driver)
{
    if (driver.ends_with("_git"))
        driver.remove_suffix(4);
    if (!driver.starts_with("rtw89_"))
        return {};
    driver.remove_prefix(6);
    if (driver == "8851be" || driver == "8851bu" || driver == "8852ae" ||
        driver == "8852au" || driver == "8852be" || driver == "8852bu" ||
        driver == "8852bte" || driver == "8852ce" || driver == "8852cu")
        return Rtw89Mac::Ax;
    if (driver == "8922ae" || driver == "8922au" || driver == "8922de")
        return Rtw89Mac::Be;
    return {};
}

// rtw89/debug.c shares the read_reg selector between readers. Check its
// width and address on every observation, even after successful acquisition.
inline std::optional<uint32_t> ParseRtw89Register(std::string_view line, uint32_t expected)
{
    constexpr std::string_view prefix = "get 4 bytes at 0x";
    if (line.ends_with('\n'))
        line.remove_suffix(1);
    if (!line.starts_with(prefix))
        return {};
    line.remove_prefix(prefix.size());
    if (line.size() != 19 || line.substr(8, 3) != "=0x")
        return {};
    const auto parse = [](std::string_view field, uint32_t& word) {
        const auto end = field.data() + field.size();
        const auto result = std::from_chars(field.data(), end, word, 16);
        return result.ec == std::errc{} && result.ptr == end;
    };
    uint32_t address = 0, value = 0;
    if (!parse(line.substr(0, 8), address) || address != expected ||
        !parse(line.substr(11), value) || value == UINT32_MAX ||
        value == 0xdeadbeef || value == 0xeaeaeaea || value == 0xbabecafe)
        return {};
    return value;
}

struct Rtw89ApPort
{
    uint32_t index;
    uint32_t tsfLow;
};

// rtw89/{mac.h,reg.h}: port_cfg and tsftr_l have a 0x40 stride.
// Barista starts a single-link AP. Never probe a possibly powered-off CMAC1.
template<class ReadConfig>
std::optional<Rtw89ApPort> FindRtw89ApPort(Rtw89Mac mac, ReadConfig readConfig)
{
    const uint32_t base = mac == Rtw89Mac::Ax ? 0xc400 : 0x10400;
    std::optional<Rtw89ApPort> result;
    for (uint32_t port = 0; port < 5; ++port)
    {
        const auto address = base + port * 0x40;
        const auto config = readConfig(address);
        if (!config)
            return {};
        // PORT_FUNC_EN, NET_TYPE_AP (3), BCNTX_EN.
        if ((*config & 0x1c04) != 0x1c04)
            continue;
        if (result)
            return {};
        result = Rtw89ApPort{port, address + 0x38};
    }
    return result;
}
}
