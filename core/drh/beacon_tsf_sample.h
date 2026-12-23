#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace barista::drh
{
// The beacon body carries AP time. Radiotap TSFT belongs to the observer.
inline std::optional<uint64_t> ReadBeaconTsf(std::span<const uint8_t> packet,
    const std::array<uint8_t, 6>& bssid)
{
    if (packet.size() < 8 || packet[0] != 0)
        return {};
    const std::size_t header = packet[2] | (packet[3] << 8);
    if (header < 8 || header + 36 > packet.size())
        return {};

    // Each presence word's high bit announces another word. TSFT, when
    // present, is eight-byte aligned relative to the radiotap header.
    std::size_t pos = 8;
    while (packet[pos - 1] & 0x80)
    {
        pos += 4;
        if (pos > header)
            return {};
    }
    if (packet[4] & 1)
        pos = ((pos + 7) & ~std::size_t{7}) + 8;
    if (pos > header)
        return {};
    if (packet[4] & 2)
    {
        if (pos == header || (packet[pos] & 0x40)) // missing flags or bad FCS
            return {};
        if ((packet[pos] & 0x10) && header + 36 + 4 > packet.size())
            return {}; // FCS trailer cannot count towards the fixed fields
    }

    const auto frame = packet.subspan(header);
    // Ordinary unfragmented beacon with a 24-byte management header.
    if (frame[0] != 0x80 || (frame[1] & 0xc7) || (frame[22] & 0x0f) ||
        (bssid[0] & 1) || bssid == std::array<uint8_t, 6>{} ||
        !std::all_of(frame.begin() + 4, frame.begin() + 10, [](uint8_t b) { return b == 0xff; }) ||
        !std::equal(bssid.begin(), bssid.end(), frame.begin() + 10) ||
        !std::equal(bssid.begin(), bssid.end(), frame.begin() + 16))
        return {};

    uint64_t tsf = 0;
    for (std::size_t i = 0; i < 8; ++i)
        tsf |= static_cast<uint64_t>(frame[24 + i]) << (i * 8);
    return tsf ? std::optional<uint64_t>{tsf} : std::nullopt;
}
}
