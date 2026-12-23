#pragma once

#include "reference_tsf_clock.h"

namespace barista::drh
{
// One AP register clock per transport. The caller serializes updates and
// reads. Only the low 32 bits of TSF are needed on the wire. Sampling that
// word also avoids changing the shared debugfs selector during streaming.
class PortableApTsfClock
{
public:
    bool SampleRegister(std::optional<uint32_t> value, int64_t beforeUs, int64_t afterUs)
    {
        if (m_rxOffset || !value || beforeUs <= 0 || afterUs < beforeUs ||
            afterUs - beforeUs > 1000)
            return false;
        const auto midpoint = beforeUs + (afterUs - beforeUs) / 2;
        if (!m_clock.Update(*value, midpoint))
            return false;
        m_lastRegisterUs = midpoint;
        return true;
    }

    // After a short holdover, align the RX estimate to the last AP clock
    // at the same instant. Keep that displacement fixed for the session.
    // Feed only fresh observations through the same drift and jump limits.
    bool SampleRadiotap(std::optional<uint32_t> rx, int64_t ageUs, int64_t nowUs)
    {
        if (!rx || ageUs < 0 || ageUs > MaxRxAgeUs || nowUs - ageUs <= m_lastRxUs ||
            nowUs - m_lastRegisterUs < HandoffUs || !m_clock.Healthy(nowUs))
            return false;
        m_lastRxUs = nowUs - ageUs;
        const auto offset = m_rxOffset ? *m_rxOffset : *m_clock.Timestamp(nowUs) - *rx;
        if (!m_clock.Update(*rx + offset, nowUs))
            return false;
        m_rxOffset = offset;
        return true;
    }

    // Only compare independent, fresh estimates, never the calibrated backup
    // against itself. The signed displacement is modulo the wire counter.
    std::optional<int32_t> RegisterMinusRx(std::optional<uint32_t> rx, int64_t ageUs, int64_t nowUs) const
    {
        if (m_rxOffset || !rx || ageUs < 0 || ageUs > MaxRxAgeUs ||
            nowUs - m_lastRegisterUs >= HandoffUs || !m_clock.Healthy(nowUs))
            return {};
        return static_cast<int32_t>(*m_clock.Timestamp(nowUs) - *rx);
    }

    bool UsingRadiotap() const { return m_rxOffset.has_value(); }
    bool Healthy(int64_t nowUs) const { return m_clock.Healthy(nowUs); }
    int64_t SpreadUs() const { return m_clock.SpreadUs(); }
    std::optional<uint32_t> Timestamp(int64_t nowUs) const { return m_clock.Timestamp(nowUs); }

private:
    static constexpr int64_t MaxRxAgeUs = 100000;
    static constexpr int64_t HandoffUs = 250000;
    ReferenceTsfClock m_clock;
    int64_t m_lastRegisterUs = 0;
    int64_t m_lastRxUs = 0;
    std::optional<uint32_t> m_rxOffset;
};
}
