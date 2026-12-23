#include "drh/reference_tsf_clock.h"
#include "drh/encoder/video_packet_schedule.h"

#include <cstdlib>
#include <iostream>

namespace
{
using namespace barista::drh;

void Expect(bool ok, const char* message)
{
    if (!ok)
    {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

bool FileRead(ReferenceTsfClock& clock, int64_t host, uint64_t tsf, int duration = 40)
{
    std::array<uint8_t, 8> bytes{};
    std::memcpy(bytes.data(), &tsf, sizeof(tsf));
    return clock.SampleFile(bytes, host - duration / 2, host + duration / 2);
}

void CheckEpoch(int64_t epoch)
{
    ReferenceTsfClock clock;
    // AP and host can start minutes apart. Force the AP low word through
    // wrap while the host is still in the same monotonic epoch.
    const int64_t start = 0x100000000LL - 900000 - epoch;
    for (int i = 0; i < 50; ++i)
    {
        const auto t = start + i * 102400LL;
        const auto lag = i % 7 == 0 ? 1800 : 80 + 20 * (i % 3);
        const bool valid = clock.Update(t + epoch, t + lag);
        if (i < 6)
        {
            Expect(!valid && !clock.Timestamp(t + lag), "published unconfirmed epoch");
            continue;
        }
        Expect(valid && clock.Healthy(t + 5000), "stable beacons rejected");
        const auto tsf = clock.Timestamp(t + 5000);
        const uint32_t atSend = static_cast<uint32_t>(t + epoch + 5000);
        Expect(tsf && atSend - *tsf <= 120, "epoch or rollover error");
        Expect(atSend + 500 - FormatVideoTimestamp(*tsf) < 8000,
            "modeled delivery outside freshness window");
    }
}
}

int main()
{
    for (int64_t epoch : {0LL, 600000000LL, -840000000LL, 2147483647LL, -2147483648LL})
        CheckEpoch(epoch);

    ReferenceTsfClock clock;
    constexpr int64_t host = 1000000000;
    constexpr uint64_t ap = 5000000;
    for (int i = 0; i < 12; ++i)
    {
        const auto t = host + i * 4000;
        Expect(!FileRead(clock, t, UINT64_MAX), "missing callback sentinel accepted");
        Expect(!FileRead(clock, t, ap), "frozen exporter accepted");
        Expect(!FileRead(clock, t, ap + i * 4000, 2000), "slow file read accepted");
        Expect(!clock.SampleFile(std::array<uint8_t, 9>{}, t, t + 2), "wrong width accepted");
    }
    Expect(!clock.Healthy(host + 50000), "invalid source was trusted");
    clock = {};
    for (int i = 0; i <= 6; ++i)
        Expect(FileRead(clock, host + 4000 * i, ap + 4000 * i) == (i == 6), "file priming error");
    Expect(!clock.SampleFile({}, host + 50000, host + 50010), "short read accepted");
    Expect(clock.Healthy(host + 124000) && clock.Timestamp(host + 124000) == ap + 124000,
        "one missing read changed the epoch");
    Expect(FileRead(clock, host + 224000, ap + 224000), "recovery after gap failed");
    Expect(!FileRead(clock, host + 324000, 7), "backward reset adopted");
    Expect(!FileRead(clock, host + 424000, ap + 300424000), "forward reset adopted");
    Expect(!clock.Healthy(host + 1224000), "stale source healthy");
    Expect(!FileRead(clock, host + 1324000, ap + 1324000), "relocked in a stale session");
    Expect(clock.Timestamp(host + 1324000) == ap + 1324000, "fell back to host time");

    clock = {};
    for (int i = 0; i < 30; ++i)
        Expect(!clock.Update(ap + i * 102400, host + i * 102400 + (i % 2) * 1300),
            "unstable reference locked");
    clock = {};
    for (int i = 0; i < 600; ++i)
    {
        const auto t = host + i * 100000LL;
        const auto reference = ap + i * 100010LL;
        clock.Update(reference, t);
        if (i >= 6)
            Expect(clock.Healthy(t) && clock.Timestamp(t) == reference - 10, "drift tracking failed");
    }
    std::cout << "AP reference acquisition, drift, rollover and holdover tests passed\n";
}
