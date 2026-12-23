#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace barista::drh
{
// Startup experiment for a stable RX clock whose offset from AP time is
// unknown. The receiver gives no signed timing error. Test a finite set of
// hypotheses, once per association. Never interpret a request as a lost frame.
// Observe and Timestamp are serialized with the monitor estimator.
class MonitorPhaseTrial
{
public:
    struct Feedback
    {
        int64_t nowUs;
        int64_t sampleAgeUs;
        uint64_t videoPackets;
        uint64_t resyncRequests;
        bool waiting;
    };

    // One observation per valid input report, after protocol readiness.
    std::optional<std::string> Observe(const Feedback& input)
    {
        if (m_done)
            return {};
        if (!m_started)
        {
            if (!input.videoPackets)
                return {};
            m_started = true;
            m_lastInputUs = input.nowUs;
            BeginWindow(input);
        }
        const auto gap = input.nowUs - m_lastInputUs;
        m_lastInputUs = input.nowUs;
        if (gap < 0 || gap > 250000 || input.sampleAgeUs < 0 || input.sampleAgeUs > 250000)
            return Finish(input, "inconclusive-input-or-clock-gap");

        // Ignore feedback during the ramp and a short settling period.
        if (m_settling)
        {
            if (input.nowUs - m_changedUs < 1000000)
                return {};
            m_settling = false;
            BeginWindow(input);
        }
        ++m_reports;
        m_waiting += input.waiting;
        // Leave an extra second in the first window. Some pads take more
        // than a second after the first frame to begin requesting recovery.
        const bool startup = !m_candidate && !m_confirming;
        if (input.nowUs - m_windowUs < (startup ? 3000000 : 2000000))
            return {};

        const auto video = input.videoPackets - m_video;
        const auto requests = input.resyncRequests - m_requests;
        const auto active = 100 * (m_reports - m_waiting) / m_reports;
        const auto summary = " tested_us=" + std::to_string(m_targetUs) +
            " active_pct=" + std::to_string(active) + " resync=" + std::to_string(requests) +
            " input=" + std::to_string(m_reports) + " video_packets=" + std::to_string(video);
        if (video < 200 || m_reports < 100)
            return Finish(input, "inconclusive-sparse-traffic") + summary;
        BeginWindow(input);

        const bool failing = active <= 40 && requests >= (startup ? 45u : 30u);
        const bool recovered = active >= 95 && requests <= 10;
        if (!m_candidate)
        {
            // Disarm permanently on a healthy or ambiguous startup. No
            // retuning a working session in response to later congestion.
            if (!failing)
                return Finish(input, "baseline-unchanged") + summary;
            if (!m_confirming)
            {
                m_confirming = true;
                return "confirm-baseline-failure" + summary;
            }
        }
        else if (recovered)
        {
            if (m_confirming)
            {
                m_done = true;
                return "retained-for-session" + summary;
            }
            m_confirming = true;
            return "confirm-candidate" + summary;
        }
        else if (!failing)
            return Finish(input, "inconclusive-feedback") + summary;

        if (m_candidate == Candidates.size())
            return Finish(input, "exhausted") + summary;
        m_confirming = false;
        m_settling = true;
        SetTarget(input.nowUs, Candidates[m_candidate++]);
        return "try" + summary + " next_us=" + std::to_string(m_targetUs);
    }

    int32_t OffsetUs(int64_t nowUs) const
    {
        const auto elapsed = std::clamp<int64_t>(nowUs - m_changedUs, 0, RampUs);
        return m_fromUs + static_cast<int32_t>((m_targetUs - m_fromUs) * elapsed / RampUs);
    }

    uint32_t Timestamp(uint32_t estimate, int64_t nowUs)
    {
        // A negative slew can overlap a temporary hold by the base estimator.
        // Keep publication monotonic, including across a 32-bit wire rollover.
        const uint32_t stamp = estimate + static_cast<uint32_t>(OffsetUs(nowUs));
        if (m_lastStamp && nowUs - m_lastReadUs < 1000000 &&
            static_cast<int32_t>(stamp - *m_lastStamp) < 0)
            return *m_lastStamp;
        m_lastReadUs = nowUs;
        m_lastStamp = stamp;
        return stamp;
    }

private:
    static constexpr int64_t RampUs = 750000;
    static constexpr std::array<int32_t, 8> Candidates{
        -3000, 3000, -6000, 6000, -9000, 9000, -12000, 12000};

    void BeginWindow(const Feedback& input)
    {
        m_windowUs = input.nowUs;
        m_video = input.videoPackets;
        m_requests = input.resyncRequests;
        m_waiting = m_reports = 0;
    }

    void SetTarget(int64_t nowUs, int32_t target)
    {
        m_fromUs = OffsetUs(nowUs);
        m_changedUs = nowUs;
        m_targetUs = target;
    }

    std::string Finish(const Feedback& input, std::string_view reason)
    {
        SetTarget(input.nowUs, 0);
        m_done = true;
        return std::string(reason) + " next_us=0";
    }

    bool m_started = false, m_done = false, m_confirming = false, m_settling = false;
    std::size_t m_candidate = 0;
    int64_t m_lastInputUs = 0, m_windowUs = 0, m_changedUs = 0, m_lastReadUs = 0;
    int32_t m_fromUs = 0, m_targetUs = 0;
    uint64_t m_video = 0, m_requests = 0, m_reports = 0, m_waiting = 0;
    std::optional<uint32_t> m_lastStamp;
};
}
