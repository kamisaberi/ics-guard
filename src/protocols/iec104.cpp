// File: /home/kami/ics-guard/src/protocols/iec104.cpp

#include "ics_guard/protocols/iec104.hpp"
#include <algorithm>
#include <cmath>

namespace ics_guard::protocols {

namespace {
    inline float slog1p(double x) noexcept {
        if (!std::isfinite(x)) return 0.0f;
        const double ax = std::abs(x);
        const double v = std::log1p(ax);
        return static_cast<float>(x < 0.0 ? -v : v);
    }

    inline bool is_telecontrol_type(uint8_t type_id) noexcept {
        // Single=45, Double=46, RegStep=47, Time-tagged commands=58..64
        return (type_id == 45 || type_id == 46 || type_id == 47 ||
                (type_id >= 58 && type_id <= 64));
    }

    inline bool is_interrogation_type(uint8_t type_id) noexcept {
        // C_IC_NA_1=100 (General), C_CI_NA_1=101 (Counter — ELECTRON attack)
        return (type_id == 100 || type_id == 101);
    }
} // namespace

void Iec104FlowState111::reset() noexcept {
    total_frames = 0;
    i_frames = 0;
    s_frames = 0;
    u_frames = 0;
    telecontrol_frames = 0;
    cot_act_frames = 0;
    pn_frames = 0;
    last_ts_ns = 0;
    apdu_len_sum = 0.0;
    apdu_len_sq_sum = 0.0;
    type_hist.fill(0);
    cot_hist.fill(0);
    unique_types_seen = 0;
}

bool Iec104Validator::parse_asdu(
    std::span<const uint8_t> frame,
    Iec104AsduView& out) noexcept
{
    out = Iec104AsduView{};

    if (frame.size() < MIN_APCI_LEN || frame[0] != 0x68) {
        return false;
    }

    const uint8_t apdu_len = frame[1];
    if (apdu_len < 4 || apdu_len > MAX_APDU_LEN) {
        return false;
    }

    const size_t total_len = static_cast<size_t>(apdu_len) + 2U;
    if (total_len > frame.size()) {
        return false;
    }

    out.apdu_len = apdu_len;
    out.ctrl0 = frame[2];

    if ((out.ctrl0 & 0x01U) != 0U) {
        out.frame_format = ((out.ctrl0 & 0x03U) == 0x03U) ? 3U : 1U;
        out.has_asdu = false;
        return true;
    }

    // I-format frame must carry a complete 6-byte ASDU header inside declared apdu_len
    if (total_len < MIN_ASDU_LEN) {
        return false;
    }

    out.frame_format = 0U;
    out.has_asdu = true;
    out.type_id = frame[6];
    out.vsq = frame[7];
    out.is_sequence = (out.vsq & 0x80U) != 0U;
    out.num_objects = static_cast<uint8_t>(out.vsq & 0x7FU);
    out.cot = static_cast<uint8_t>(frame[8] & 0x3FU);
    out.is_negative_confirm = (frame[8] & 0x40U) != 0U;
    out.is_test = (frame[8] & 0x80U) != 0U;
    out.originator_addr = frame[9];
    out.common_addr = static_cast<uint16_t>(frame[10]) |
                      static_cast<uint16_t>(static_cast<uint16_t>(frame[11]) << 8U);

    if (total_len >= 15U) {
        out.first_ioa = static_cast<uint32_t>(frame[12]) |
                        (static_cast<uint32_t>(frame[13]) << 8U) |
                        (static_cast<uint32_t>(frame[14]) << 16U);
        out.has_ioa = true;
    }

    return true;
}

GuardStatus Iec104Validator::validate(
    std::span<const uint8_t> frame,
    const Iec104Policy& policy) noexcept
{
    Iec104AsduView view{};
    if (!parse_asdu(frame, view)) {
        return GuardStatus::REJECT_MALFORMED_FRAME;
    }

    // U-format or S-format supervisory frames pass
    if (!view.has_asdu) {
        return GuardStatus::PASS;
    }

    const bool is_act_or_deact = (view.cot == 6U || view.cot == 8U);

    if (!policy.allow_telecontrol_activation &&
        is_telecontrol_type(view.type_id) &&
        is_act_or_deact) {
        return GuardStatus::REJECT_IEC104_SPURIOUS_TRIP;
    }

    if (policy.block_reset_process && view.type_id == 105U && is_act_or_deact) {
        return GuardStatus::REJECT_IEC104_SPURIOUS_TRIP;
    }

    if (policy.block_clock_sync && view.type_id == 103U && is_act_or_deact) {
        return GuardStatus::REJECT_IEC104_SPURIOUS_TRIP;
    }

    if (policy.block_interrogation_activation &&
        is_interrogation_type(view.type_id) &&
        is_act_or_deact) {
        return GuardStatus::REJECT_IEC104_SPURIOUS_TRIP;
    }

    return GuardStatus::PASS;
}

bool Iec104Validator::extract_111ch_features(
    std::span<const uint8_t> frame,
    Iec104FlowState111& flow_state,
    std::array<float, ASDU_FEATURE_DIM>& out_features,
    uint64_t timestamp_ns) noexcept
{
    out_features.fill(0.0f);

    Iec104AsduView v{};
    if (!parse_asdu(frame, v)) {
        return false;
    }

    flow_state.total_frames++;
    const double apdu_d = static_cast<double>(v.apdu_len);
    flow_state.apdu_len_sum += apdu_d;
    flow_state.apdu_len_sq_sum += apdu_d * apdu_d;

    if (v.frame_format == 0U) flow_state.i_frames++;
    else if (v.frame_format == 1U) flow_state.s_frames++;
    else flow_state.u_frames++;

    double dt_us = 0.0;
    if (timestamp_ns > 0 && flow_state.last_ts_ns > 0 && timestamp_ns >= flow_state.last_ts_ns) {
        dt_us = static_cast<double>(timestamp_ns - flow_state.last_ts_ns) / 1000.0;
    }
    if (timestamp_ns > 0) {
        flow_state.last_ts_ns = timestamp_ns;
    }

    const bool is_tc = v.has_asdu && is_telecontrol_type(v.type_id);
    const bool is_interr = v.has_asdu && is_interrogation_type(v.type_id);
    const bool is_act = v.has_asdu && (v.cot == 6U || v.cot == 8U);

    if (is_tc) flow_state.telecontrol_frames++;
    if (is_act) flow_state.cot_act_frames++;
    if (v.has_asdu && v.is_negative_confirm) flow_state.pn_frames++;

    if (v.has_asdu) {
        const size_t t_bin = static_cast<size_t>(v.type_id & 0x3FU);
        if (flow_state.type_hist[t_bin] == 0U) {
            flow_state.unique_types_seen++;
        }
        flow_state.type_hist[t_bin]++;

        if (v.cot >= 1U && v.cot <= 20U) {
            flow_state.cot_hist[static_cast<size_t>(v.cot - 1U)]++;
        }
    }

    const double inv_n = 1.0 / static_cast<double>(flow_state.total_frames);
    const double mean_len = flow_state.apdu_len_sum * inv_n;
    const double var_len = std::max(0.0, (flow_state.apdu_len_sq_sum * inv_n) - (mean_len * mean_len));

    // Channels [0..15]: Per-packet APCI/ASDU instantaneous descriptors
    out_features[0]  = slog1p(apdu_d);
    out_features[1]  = (v.frame_format == 0U) ? 1.0f : 0.0f;
    out_features[2]  = (v.frame_format == 1U) ? 1.0f : 0.0f;
    out_features[3]  = (v.frame_format == 3U) ? 1.0f : 0.0f;
    out_features[4]  = v.has_asdu ? slog1p(static_cast<double>(v.type_id)) : 0.0f;
    out_features[5]  = v.has_asdu ? slog1p(static_cast<double>(v.num_objects)) : 0.0f;
    out_features[6]  = (v.has_asdu && v.is_sequence) ? 1.0f : 0.0f;
    out_features[7]  = v.has_asdu ? slog1p(static_cast<double>(v.cot)) : 0.0f;
    out_features[8]  = (v.has_asdu && v.is_negative_confirm) ? 1.0f : 0.0f;
    out_features[9]  = (v.has_asdu && v.is_test) ? 1.0f : 0.0f;
    out_features[10] = v.has_asdu ? static_cast<float>(v.common_addr & 0xFFU) / 255.0f : 0.0f;
    out_features[11] = v.has_asdu ? static_cast<float>((v.common_addr >> 8U) & 0xFFU) / 255.0f : 0.0f;
    out_features[12] = is_tc ? 1.0f : 0.0f;
    out_features[13] = (v.has_asdu && v.type_id == 105U) ? 1.0f : 0.0f;
    out_features[14] = is_interr ? 1.0f : 0.0f;
    out_features[15] = v.has_ioa ? slog1p(static_cast<double>(v.first_ioa)) : 0.0f;

    // Channels [16..26]: Rolling flow-level telemetry descriptors
    out_features[16] = slog1p(static_cast<double>(flow_state.total_frames));
    out_features[17] = static_cast<float>(static_cast<double>(flow_state.i_frames) * inv_n);
    out_features[18] = static_cast<float>(static_cast<double>(flow_state.s_frames) * inv_n);
    out_features[19] = static_cast<float>(static_cast<double>(flow_state.u_frames) * inv_n);
    out_features[20] = slog1p(mean_len);
    out_features[21] = slog1p(var_len);
    out_features[22] = static_cast<float>(static_cast<double>(flow_state.telecontrol_frames) * inv_n);
    out_features[23] = static_cast<float>(static_cast<double>(flow_state.cot_act_frames) * inv_n);
    out_features[24] = static_cast<float>(static_cast<double>(flow_state.pn_frames) * inv_n);
    out_features[25] = slog1p(static_cast<double>(flow_state.unique_types_seen));
    out_features[26] = slog1p(dt_us);

    // Channels [27..90]: Folded 64-bin TypeID frequency distribution
    for (size_t i = 0; i < 64U; ++i) {
        out_features[27U + i] = static_cast<float>(static_cast<double>(flow_state.type_hist[i]) * inv_n);
    }

    // Channels [91..110]: COT 1..20 frequency distribution
    for (size_t i = 0; i < 20U; ++i) {
        out_features[91U + i] = static_cast<float>(static_cast<double>(flow_state.cot_hist[i]) * inv_n);
    }

    return true;
}

} // namespace ics_guard::protocols