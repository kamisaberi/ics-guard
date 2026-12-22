// File: /home/kami/ics-guard/include/ics_guard/defense/ttb_tripwire.hpp

#pragma once

#include "ics_guard/defense/plant_ode.h"
#include <cmath>
#include <limits>

namespace ics_guard::defense {

enum class TtbAlertLevel : unsigned char {
    SAFE = 0,
    ADVANCE_WARNING = 1,
    BREACH_IMMINENT = 2,
    INVALID_STATE = 3
};

struct TtbAssessment {
    TtbAlertLevel level{TtbAlertLevel::SAFE};
    double        temp_dot_c_s{0.0};
    double        t_equilibrium_c{0.0};
    double        ttb_sec{std::numeric_limits<double>::infinity()};
    bool          should_trip_early{false};
};

// Package A5: Exact analytical Time-to-Breach (TTB) predictive tripwire for plant_ode.c
class TtbPredictiveTripwire {
public:
    [[nodiscard]] static TtbAssessment evaluate(
        const plant_state_t& state,
        const plant_control_t& control,
        double max_temp_c = 120.0,
        double warning_horizon_s = 15.0) noexcept
    {
        TtbAssessment out{};

        if (!std::isfinite(state.temperature) || !std::isfinite(control.heater_power) ||
            !std::isfinite(control.valve_opening) || !std::isfinite(max_temp_c) ||
            !std::isfinite(warning_horizon_s) || warning_horizon_s <= 0.0) {
            out.level = TtbAlertLevel::INVALID_STATE;
            out.ttb_sec = 0.0;
            out.should_trip_early = true;
            return out;
        }

        const double drive = (5.0 * control.heater_power) - (0.1 * control.valve_opening);
        out.t_equilibrium_c = 65.0 + (drive / 0.05);
        out.temp_dot_c_s = drive - (0.05 * (state.temperature - 65.0));

        if (state.temperature >= max_temp_c) {
            out.level = TtbAlertLevel::BREACH_IMMINENT;
            out.ttb_sec = 0.0;
            out.should_trip_early = true;
            return out;
        }

        // Exact solution of dT/dt = 0.05 * (T_eq - T)
        if (out.t_equilibrium_c <= max_temp_c) {
            out.level = TtbAlertLevel::SAFE;
            out.ttb_sec = std::numeric_limits<double>::infinity();
            out.should_trip_early = false;
            return out;
        }

        const double num = out.t_equilibrium_c - max_temp_c;
        const double den = out.t_equilibrium_c - state.temperature;
        out.ttb_sec = (den > 0.0 && num > 0.0) ? (-20.0 * std::log(num / den)) : 0.0;

        if (!std::isfinite(out.ttb_sec) || out.ttb_sec <= 0.0) {
            out.level = TtbAlertLevel::BREACH_IMMINENT;
            out.ttb_sec = 0.0;
            out.should_trip_early = true;
        } else if (out.ttb_sec <= warning_horizon_s) {
            out.level = TtbAlertLevel::ADVANCE_WARNING;
            out.should_trip_early = true;
        } else {
            out.level = TtbAlertLevel::SAFE;
            out.should_trip_early = false;
        }
        return out;
    }
};

} // namespace ics_guard::defense