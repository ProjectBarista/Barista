#include "drh/beacon_tsf_sample.h"

#include <cstdlib>
#include <iostream>
#include <vector>

namespace
{
using barista::drh::ReadBeaconTsf;
constexpr std::array<uint8_t, 6> Ap{2, 1, 2, 3, 4, 5};
constexpr uint64_t Timestamp = 0xfedcba9876543210ULL;

void Expect(bool ok, const char* message)
{
    if (!ok)
    {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

std::vector<uint8_t> Beacon(std::vector<uint8_t> header)
{
    header[2] = static_cast<uint8_t>(header.size());
    header.insert(header.end(), {0x80, 0, 0, 0, 255, 255, 255, 255, 255, 255});
    header.insert(header.end(), Ap.begin(), Ap.end());
    header.insert(header.end(), Ap.begin(), Ap.end());
    header.insert(header.end(), {0x10, 0, 0x10, 0x32, 0x54, 0x76, 0x98, 0xba, 0xdc, 0xfe, 100, 0, 1, 0});
    return header;
}
}

int main()
{
    Expect(ReadBeaconTsf(Beacon({0,0,0,0,0,0,0,0}), Ap) == Timestamp, "TSFT incorrectly required");
    const auto packet = Beacon({0,0,0,0,3,0,0,128, 0,0,0,0, 0,0,0,0, 1,2,3,4,5,6,7,8, 0});
    Expect(ReadBeaconTsf(packet, Ap) == Timestamp, "observer TSFT confused with beacon time");
    for (std::size_t i = 0; i < packet.size(); ++i)
        Expect(!ReadBeaconTsf(std::span{packet}.first(i), Ap), "truncated packet accepted");
    for (int i : {0, 3, 24, 25, 26, 29, 35, 41})
    {
        auto bad = packet;
        bad[i] ^= 0x40;
        Expect(!ReadBeaconTsf(bad, Ap), "invalid header, FCS or address accepted");
    }
    auto zero = packet;
    std::fill_n(zero.begin() + 25 + 24, 8, 0);
    Expect(!ReadBeaconTsf(zero, Ap), "zero AP time accepted");
    Expect(!ReadBeaconTsf(Beacon({0,0,0,0,0,0,0,128}), Ap), "missing extension accepted");
    Expect(!ReadBeaconTsf(Beacon({0,0,0,0,1,0,0,0}), Ap), "missing TSFT accepted");
    Expect(!ReadBeaconTsf(Beacon({0,0,0,0,2,0,0,0}), Ap), "missing flags accepted");
    auto fcs = Beacon({0,0,0,0,2,0,0,0,0x10});
    Expect(!ReadBeaconTsf(fcs, Ap), "missing FCS trailer accepted");
    fcs.insert(fcs.end(), 4, 0);
    Expect(ReadBeaconTsf(fcs, Ap) == Timestamp, "FCS trailer displaced timestamp");
    std::cout << "Beacon TSF sample tests passed\n";
}
