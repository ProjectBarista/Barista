#include "drh/monitor_phase_trial.h"
#include "drh/monitor_tsf_estimator.h"
#include "drh/encoder/video_packet_schedule.h"

#include <cstdlib>
#include <iostream>
#include <string>

namespace
{
using namespace barista::drh;

void Expect(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

struct Session
{
    MonitorPhaseTrial trial;
    MonitorPhaseTrial::Feedback input{0, 5, 1, 0, true};
    std::string last;

    void Tick(bool waiting, bool request, bool video = true)
    {
        input.waiting = waiting;
        if (auto result = trial.Observe(input))
            last = *result;
        input.nowUs += 10000;
        input.videoPackets += video ? 3 : 0;
        input.resyncRequests += request;
    }

    void Fail(int ticks)
    {
        for (int i = 0; i < ticks; ++i)
            Tick(true, i % 2 == 0);
    }
};

// Simulate a stable, biased RX clock through the real estimator, format
// stamping and 32-bit rollover. This is a model of the freshness check,
// not a simulation of decoder state or a physical playback test.
void Simulate(int bias, bool expectRecovery)
{
    MonitorTsfEstimator clock;
    Session s;
    uint32_t last = 0;
    for (int i = 0; i < 3500; ++i)
    {
        const auto now = 1000000 + s.input.nowUs;
        const auto ap = static_cast<uint32_t>(0xffb00000u + s.input.nowUs);
        Expect(clock.Update(static_cast<uint32_t>(ap + bias), now), "RX sample rejected");
        const auto published = s.trial.Timestamp(*clock.Timestamp(now), s.input.nowUs);
        if (i)
            Expect(published - last >= 9680 && published - last <= 10320, "phase stepped or reversed");
        last = published;
        const bool stale = uint32_t(ap + 500 - FormatVideoTimestamp(published)) >= 8000;
        s.Tick(stale, stale && i % 2 == 0);
    }
    const auto offset = s.trial.OffsetUs(s.input.nowUs);
    if (expectRecovery)
    {
        Expect(s.last.starts_with("retained-for-session"), "successful candidate not confirmed");
        Expect(offset != 0 && uint32_t(1750 - bias - offset) < 8000, "retained stale phase");
    }
    else
    {
        Expect(s.last.starts_with(bias ? "exhausted" : "baseline-unchanged"), "wrong final state");
        Expect(offset == 0, "baseline not restored");
    }
}
}

int main()
{
    Simulate(0, false);
    for (int bias : {2000, 8500, -9500, 13000, -17500})
        Simulate(bias, true);
    Simulate(500000, false);
    Simulate(-500000, false);

    Session s;
    for (int i = 0; i <= 300; ++i)
        s.Tick(true, i >= 140 && i % 2 == 0);
    Expect(s.last.starts_with("confirm-baseline") && s.trial.OffsetUs(4000000) == 0,
        "started without two failing windows");
    for (int i = 0; i < 200; ++i)
        s.Tick(false, false);
    s.Fail(1000);
    Expect(s.trial.OffsetUs(s.input.nowUs) == 0 && s.last.starts_with("baseline-unchanged"),
        "late congestion retriggered calibration");

    s = {};
    s.Fail(600);
    for (int i = 0; i <= 200; ++i)
        s.Tick(false, false);
    Expect(s.last.starts_with("confirm-candidate"), "skipped confirmation");
    s.Fail(200);
    Expect(s.last.starts_with("try") && s.last.ends_with("next_us=3000"), "false recovery retained");
    s.input.sampleAgeUs = 500000;
    s.Fail(100);
    Expect(s.last.starts_with("inconclusive-input") && !s.trial.OffsetUs(s.input.nowUs),
        "stale monitor did not restore baseline");
    s = {};
    s.Fail(601);
    s.input.nowUs += 300000;
    s.Fail(100);
    Expect(s.last.starts_with("inconclusive-input") && !s.trial.OffsetUs(s.input.nowUs),
        "missed input outage");
    s = {};
    for (int i = 0; i < 500; ++i)
        s.Tick(true, true, false);
    Expect(s.last.starts_with("inconclusive-sparse"), "tested without ongoing video");
    s = {};
    s.Fail(501);
    const auto before = s.trial.Timestamp(90000, s.input.nowUs);
    Expect(s.trial.Timestamp(90000, s.input.nowUs + 5000) == before, "hold reversed clock");
    s.trial = {};
    Expect(s.trial.Timestamp(77, 1) == 77, "reassociation retained a stale stamp");
    std::cout << "Monitor phase trial tests passed\n";
}
