// File: /home/kami/ics-guard/src/defense/cbf_safety_gate.cpp

#include "ics_guard/defense/cbf_safety_gate.hpp"
#include <algorithm>
#include <cmath>

namespace ics_guard::defense {

namespace {
    inline double clamp_unit(double v) noexcept {
        if (!std::isfinite(v)) return 0.0;
        return std::clamp(v, 0.0, 1.0);
    }
} // namespace

GuardStatus CbfSafetyGate::evaluate(
    const plant_state_t& state,
    const plant_control_t& control,
    const CbfSafetyLimits& limits) noexcept
{
    if (!plant_state_is_safe(&state, limits.max_temp_c, limits.max_vibration, limits.max_pressure_psi)) {
        return GuardStatus::REJECT_CBF_INVARIANCE_BREACH;
    }

    if (!plant_cbf_check_invariance(&state, &control, limits.max_temp_c, limits.nagumo_alpha)) {
        return GuardStatus::REJECT_CBF_INVARIANCE_BREACH;
    }

    return GuardStatus::PASS;
}

CbfRecourseResult CbfSafetyGate::project_safe_control(
    const plant_state_t& state,
    const plant_control_t& nominal_control,
    const CbfSafetyLimits& limits) noexcept
{
    CbfRecourseResult res{};
    res.initial_status = evaluate(state, nominal_control, limits);

    const plant_control_t nom{
        clamp_unit(nominal_control.heater_power),
        clamp_unit(nominal_control.pump_speed),
        clamp_unit(nominal_control.valve_opening)
    };
    res.safe_control = nom;

    if (!std::isfinite(state.temperature) || !std::isfinite(state.vibration) ||
        !std::isfinite(state.pressure) || !std::isfinite(limits.max_temp_c) ||
        !std::isfinite(limits.nagumo_alpha)) {
        res.safe_control = plant_control_t{0.0, 0.0, 1.0};
        res.feasible = false;
        res.barrier_h = 0.0;
        res.barrier_h_dot = 0.0;
        res.l1_cost = std::abs(res.safe_control.heater_power - nom.heater_power) +
                      std::abs(res.safe_control.pump_speed - nom.pump_speed) +
                      std::abs(res.safe_control.valve_opening - nom.valve_opening);
        return res;
    }

    // Exact Nagumo inequality from plant_ode.c:
    //   5.0 * u1 - 0.1 * u3 <= c(T),  c(T) = 0.05 * (T - 65.0) + alpha * (T_max - T)
    const double rhs = 0.05 * (state.temperature - 65.0) + limits.nagumo_alpha * (limits.max_temp_c - state.temperature);
    const double lhs = 5.0 * nom.heater_power - 0.1 * nom.valve_opening;
    const double violation = lhs - rhs;

    if (violation > 0.0) {
        constexpr double a1 = 5.0;
        constexpr double a3 = -0.1;
        constexpr double norm_sq = (a1 * a1) + (a3 * a3); // 25.01
        const double lambda = violation / norm_sq;

        double u1 = clamp_unit(nom.heater_power - a1 * lambda);
        double u3 = clamp_unit(nom.valve_opening - a3 * lambda);

        // First clamp heater power u1 downward; if u1 hits 0 and rhs < 0, open cooling valve u3
        if ((5.0 * u1 - 0.1 * u3) > rhs) {
            u1 = clamp_unit((rhs + 0.1 * u3) / 5.0);
        }
        if ((5.0 * u1 - 0.1 * u3) > rhs) {
            u3 = clamp_unit((5.0 * u1 - rhs) / 0.1);
        }

        res.safe_control.heater_power = u1;
        res.safe_control.valve_opening = u3;
    }

    res.barrier_h = plant_cbf_evaluate(&state, limits.max_temp_c);
    res.barrier_h_dot = plant_cbf_dot_evaluate(&state, &res.safe_control);

    const bool state_ok = plant_state_is_safe(&state, limits.max_temp_c, limits.max_vibration, limits.max_pressure_psi);
    const bool inv_ok = plant_cbf_check_invariance(&state, &res.safe_control, limits.max_temp_c, limits.nagumo_alpha);
    res.feasible = state_ok && inv_ok;

    res.l1_cost = std::abs(res.safe_control.heater_power - nom.heater_power) +
                  std::abs(res.safe_control.pump_speed - nom.pump_speed) +
                  std::abs(res.safe_control.valve_opening - nom.valve_opening);
    return res;
}

bool CbfSafetyGate::project_box_envelope(
    std::span<const float> state_in,
    std::span<const float> lo_safe,
    std::span<const float> hi_safe,
    std::span<float> state_out) noexcept
{
    const size_t n = state_in.size();
    if (n == 0 || lo_safe.size() != n || hi_safe.size() != n || state_out.size() != n) {
        return false;
    }

    for (size_t i = 0; i < n; ++i) {
        const float lo = lo_safe[i];
        const float hi = hi_safe[i];
        if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) {
            return false;
        }
        const float v = state_in[i];
        if (!std::isfinite(v)) {
            state_out[i] = 0.5f * (lo + hi);
        } else {
            state_out[i] = std::clamp(v, lo, hi);
        }
    }
    return true;
}

} // namespace ics_guard::defense