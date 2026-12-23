#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

namespace barista::drh
{
// One reference for the lifetime of an AP. Samples must measure AP time
// directly (beacon bodies, driver exporter or AP registers) for acquisition.
// An aligned backup can track drift only within the locked clock's bounds.
// The caller serializes reads and updates. All units are microseconds.
class ReferenceTsfClock
{
public:
    static constexpr int64_t HoldoverUs = 1000000;

    bool SampleFile(std::span<const uint8_t> bytes, int64_t beforeUs, int64_t afterUs)
    {
        if (bytes.size() != sizeof(uint64_t) || beforeUs <= 0 ||
            afterUs < beforeUs || afterUs - beforeUs > 1000)
            return false;
        uint64_t value = 0;
        std::memcpy(&value, bytes.data(), sizeof(value));
        return Update(value, beforeUs + (afterUs - beforeUs) / 2);
    }

    bool Update(uint64_t tsf, int64_t atUs)
    {
        if (atUs <= 0 || tsf <= 1 || tsf == UINT64_MAX ||
            atUs <= m_lastSampleUs)
            return false;

        // Only the low word is transmitted. Center offsets on one reference
        // before ordering them, including across both signed and wire wrap.
        const auto offset = static_cast<uint32_t>(tsf) - static_cast<uint32_t>(atUs);
        if (m_locked)
        {
            const auto error = static_cast<int32_t>(offset - m_offset);
            if (!Healthy(atUs) || error < -2000 || error > 2000)
                return false;
        }
        if (!m_locked && m_count && atUs - m_lastSampleUs > 500000)
            m_count = 0;
        if (m_count)
        {
            const auto advance = static_cast<uint32_t>(tsf) - m_lastLow;
            const auto error = int64_t(advance) - (atUs - m_lastSampleUs);
            if (advance == 0 || error < -3000 || error > 3000)
            {
                if (m_locked)
                    return false;
                m_count = 0;
            }
        }
        if (!m_count)
            m_center = offset;
        m_lastSampleUs = atUs;
        m_lastLow = static_cast<uint32_t>(tsf);
        m_window[m_index] = static_cast<int32_t>(offset - m_center);
        m_index = (m_index + 1) % m_window.size();
        if (m_count < m_window.size())
            ++m_count;
        if (m_count < m_window.size())
            return false;

        auto sorted = m_window;
        std::sort(sorted.begin(), sorted.end());
        // Reject an unstable window. Trim both extremes and take the next
        // least delayed sample. Constant observer delay remains unobservable.
        m_spreadUs = int64_t(sorted[5]) - sorted[1];
        if (m_spreadUs > 500)
            return false;
        const uint32_t candidate = m_center + static_cast<uint32_t>(sorted[5]);
        if (!m_locked)
            m_offset = candidate;
        else
        {
            // Follow oscillator drift gradually. A different epoch requires
            // a new session, even if the new counter is perfectly stable.
            const auto change = static_cast<int32_t>(candidate - m_offset);
            const auto limit = static_cast<int32_t>((atUs - m_lastGoodUs) / 1000);
            m_offset += static_cast<uint32_t>(std::clamp(change, -limit, limit));
        }
        m_locked = true;
        m_lastGoodUs = atUs;
        return true;
    }

    bool Healthy(int64_t nowUs) const
    {
        return m_locked && nowUs >= m_lastGoodUs && nowUs - m_lastGoodUs < HoldoverUs;
    }

    int64_t SpreadUs() const { return m_spreadUs; }

    // Continue the same epoch on a failed observation. The sender checks
    // Healthy before allowing media out, even when a timestamp is cached.
    std::optional<uint32_t> Timestamp(int64_t nowUs) const
    {
        if (!m_locked)
            return {};
        const auto value = static_cast<uint32_t>(nowUs) + m_offset;
        if (m_lastStamp && nowUs - m_lastReadUs < HoldoverUs &&
            static_cast<int32_t>(value - *m_lastStamp) < 0)
            return m_lastStamp;
        m_lastReadUs = nowUs;
        m_lastStamp = value;
        return value;
    }

private:
    std::array<int32_t, 7> m_window{};
    std::size_t m_count = 0, m_index = 0;
    uint32_t m_center = 0, m_offset = 0, m_lastLow = 0;
    int64_t m_lastSampleUs = 0, m_lastGoodUs = 0, m_spreadUs = 0;
    bool m_locked = false;
    mutable int64_t m_lastReadUs = 0;
    mutable std::optional<uint32_t> m_lastStamp;
};
}
