// File: /home/kami/ics-guard/include/ics_guard/defense/sensor_quarantine.hpp

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ics_guard::defense {

// Package B3: Zero-heap surgical sensor quarantine preserving healthy plant uptime
class SurgicalSensorQuarantine {
public:
    static constexpr size_t MAX_SENSORS = 1024;

    explicit constexpr SurgicalSensorQuarantine(size_t active_channels = 86) noexcept
        : total_channels_(active_channels > MAX_SENSORS ? MAX_SENSORS : (active_channels == 0 ? 1 : active_channels)) {}

    void reset() noexcept {
        mask_.fill(false);
        quarantined_count_ = 0;
    }

    bool quarantine_sensor(size_t idx) noexcept {
        if (idx >= total_channels_) return false;
        if (!mask_[idx]) {
            mask_[idx] = true;
            ++quarantined_count_;
        }
        return true;
    }

    bool release_sensor(size_t idx) noexcept {
        if (idx >= total_channels_) return false;
        if (mask_[idx]) {
            mask_[idx] = false;
            --quarantined_count_;
        }
        return true;
    }

    [[nodiscard]] bool is_quarantined(size_t idx) const noexcept {
        return (idx < total_channels_) && mask_[idx];
    }

    // Quarantines the top-k channels ranked by |attribution_score| (zero heap)
    size_t quarantine_top_k(std::span<const float> attribution_scores, size_t k_quarantine) noexcept {
        const size_t n = std::min(attribution_scores.size(), total_channels_);
        const size_t k = std::min(k_quarantine, n);
        if (k == 0) return 0;

        size_t applied = 0;
        for (size_t step = 0; step < k; ++step) {
            size_t best_idx = n;
            float best_val = -1.0f;
            for (size_t j = 0; j < n; ++j) {
                if (mask_[j]) continue;
                const float v = std::isfinite(attribution_scores[j]) ? std::abs(attribution_scores[j]) : 0.0f;
                if (v > best_val) {
                    best_val = v;
                    best_idx = j;
                }
            }
            if (best_idx < n && quarantine_sensor(best_idx)) {
                ++applied;
            } else {
                break;
            }
        }
        return applied;
    }

    // Replaces only quarantined channels with safe baseline values
    bool mask_telemetry(
        std::span<const float> observed,
        std::span<const float> baseline,
        std::span<float> out_masked) const noexcept
    {
        const size_t n = observed.size();
        if (n == 0 || n > total_channels_ || baseline.size() != n || out_masked.size() != n) {
            return false;
        }
        for (size_t j = 0; j < n; ++j) {
            out_masked[j] = mask_[j] ? baseline[j] : observed[j];
        }
        return true;
    }

    [[nodiscard]] size_t total_channels() const noexcept { return total_channels_; }
    [[nodiscard]] size_t quarantined_count() const noexcept { return quarantined_count_; }

    [[nodiscard]] double uptime_pct() const noexcept {
        const size_t healthy = (total_channels_ >= quarantined_count_)
                                   ? (total_channels_ - quarantined_count_)
                                   : 0;
        return 100.0 * static_cast<double>(healthy) / static_cast<double>(total_channels_);
    }

private:
    size_t total_channels_{86};
    size_t quarantined_count_{0};
    std::array<bool, MAX_SENSORS> mask_{};
};

} // namespace ics_guard::defense