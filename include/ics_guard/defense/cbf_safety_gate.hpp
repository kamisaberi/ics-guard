// File: /home/kami/ics-guard/include/ics_guard/defense/cbf_safety_gate.hpp

#pragma once

#include "ics_guard/core/types.hpp"
#include "ics_guard/defense/plant_ode.h"
#include <span>

namespace ics_guard::defense {

struct CbfSafetyLimits {
    double max_temp_c{120.0};
    double max_vibration{2800.0};
    double max_pressure_psi{150.0};
    double nagumo_alpha{0.5};
};

struct CbfRecourseResult {
    GuardStatus     initial_status{GuardStatus::PASS};
    plant_control_t safe_control{0.0, 0.0, 0.0};
    bool            feasible{true};
    double          barrier_h{0.0};
    double          barrier_h_dot{0.0};
    double          l1_cost{0.0};
};

class CbfSafetyGate {
public:
    [[nodiscard]] static GuardStatus evaluate(
        const plant_state_t& state,
        const plant_control_t& control,
        const CbfSafetyLimits& limits = {}) noexcept;

    // Closed-form minimum-distance projection onto the plant_ode.c Nagumo half-space
    // subject to actuator box constraints u in [0.0, 1.0]^3 (zero heap allocation).
    [[nodiscard]] static CbfRecourseResult project_safe_control(
        const plant_state_t& state,
        const plant_control_t& nominal_control,
        const CbfSafetyLimits& limits = {}) noexcept;

    // SentinelCF box-envelope projection onto calibrated safe bounds [lo_safe, hi_safe],
    // replacing any non-finite input coordinate with the envelope midpoint.
    [[nodiscard]] static bool project_box_envelope(
        std::span<const float> state_in,
        std::span<const float> lo_safe,
        std::span<const float> hi_safe,
        std::span<float> state_out) noexcept;
};

} // namespace ics_guard::defense