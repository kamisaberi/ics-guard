// File: /home/kami/ics-guard/include/ics_guard/protocols/iec104.hpp

#pragma once

#include "ics_guard/core/types.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ics_guard::protocols {

struct Iec104Policy {
    bool allow_telecontrol_activation{false};
    // Purely additive opt-in guards (false by default for full backward compatibility)
    bool block_reset_process{false};
    bool block_clock_sync{false};
    bool block_interrogation_activation{false};
};

struct Iec104AsduView {
    uint8_t  apdu_len{0};
    uint8_t  ctrl0{0};
    uint8_t  frame_format{0};         // 0 = I-format, 1 = S-format, 3 = U-format
    bool     has_asdu{false};
    uint8_t  type_id{0};
    uint8_t  vsq{0};
    bool     is_sequence{false};
    uint8_t  num_objects{0};
    uint8_t  cot{0};                  // Lower 6 bits (1..63)
    bool     is_negative_confirm{false};
    bool     is_test{false};
    uint8_t  originator_addr{0};
    uint16_t common_addr{0};
    uint32_t first_ioa{0};            // 24-bit Information Object Address when present
    bool     has_ioa{false};
};

struct Iec104FlowState111 {
    uint64_t total_frames{0};
    uint64_t i_frames{0};
    uint64_t s_frames{0};
    uint64_t u_frames{0};
    uint64_t telecontrol_frames{0};
    uint64_t cot_act_frames{0};
    uint64_t pn_frames{0};
    uint64_t last_ts_ns{0};
    double   apdu_len_sum{0.0};
    double   apdu_len_sq_sum{0.0};
    std::array<uint32_t, 64> type_hist{};
    std::array<uint32_t, 20> cot_hist{};
    uint32_t unique_types_seen{0};

    void reset() noexcept;
};

class Iec104Validator {
public:
    static constexpr size_t MIN_APCI_LEN = 6;
    static constexpr size_t MIN_ASDU_LEN = 12;
    static constexpr size_t MAX_APDU_LEN = 253;
    static constexpr size_t ASDU_FEATURE_DIM = 111;

    [[nodiscard]] static GuardStatus validate(
        std::span<const uint8_t> frame,
        const Iec104Policy& policy = {}) noexcept;

    [[nodiscard]] static bool parse_asdu(
        std::span<const uint8_t> frame,
        Iec104AsduView& out) noexcept;

    [[nodiscard]] static bool extract_111ch_features(
        std::span<const uint8_t> frame,
        Iec104FlowState111& flow_state,
        std::array<float, ASDU_FEATURE_DIM>& out_features,
        uint64_t timestamp_ns = 0) noexcept;
};

} // namespace ics_guard::protocols