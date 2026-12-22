// File: /home/kami/ics-guard/tests/test_ttb_quarantine_a5_b3.cpp

#include "ics_guard/defense/sensor_quarantine.hpp"
#include "ics_guard/defense/ttb_tripwire.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <limits>

#define REQUIRE(cond)                                                              \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " #cond << std::endl;   \
            return 1;                                                              \
        }                                                                          \
    } while (0)

int main() {
    using ics_guard::defense::SurgicalSensorQuarantine;
    using ics_guard::defense::TtbAlertLevel;
    using ics_guard::defense::TtbPredictiveTripwire;

    std::cout << "========================================================\n"
              << "  ICS-GUARD PACKAGES A5 (TTB) & B3 (QUARANTINE) TESTS\n"
              << "========================================================\n";

    // 1. Package A5: Safe equilibrium -> infinite TTB
    const plant_state_t cool{70.0, 1200.0, 100.0};
    const plant_control_t idle{0.1, 0.5, 0.5};
    const auto safe = TtbPredictiveTripwire::evaluate(cool, idle, 120.0, 15.0);
    REQUIRE(safe.level == TtbAlertLevel::SAFE);
    REQUIRE(std::isinf(safe.ttb_sec));
    REQUIRE(safe.should_trip_early == false);

    // 2. Active heating runaway approaching 120 C within 15 s horizon
    const plant_state_t hot{110.0, 1200.0, 100.0};
    const plant_control_t full_heat{1.0, 0.5, 0.0};
    const auto warn = TtbPredictiveTripwire::evaluate(hot, full_heat, 120.0, 15.0);
    REQUIRE(warn.level == TtbAlertLevel::ADVANCE_WARNING);
    REQUIRE(warn.should_trip_early == true);
    REQUIRE(warn.ttb_sec > 0.0 && warn.ttb_sec <= 15.0);

    // Cross-check analytical TTB against RK4 integration within 0.05 s
    plant_state_t sim = hot;
    const double dt = 0.01;
    double elapsed = 0.0;
    while (sim.temperature < 120.0 && elapsed < 30.0) {
        plant_ode_step_rk4(&sim, &full_heat, dt);
        elapsed += dt;
    }
    REQUIRE(std::abs(elapsed - warn.ttb_sec) < 0.05);

    // 3. NaN state fails closed
    const plant_state_t nan_st{std::numeric_limits<double>::quiet_NaN(), 1200.0, 100.0};
    REQUIRE(TtbPredictiveTripwire::evaluate(nan_st, idle).level == TtbAlertLevel::INVALID_STATE);
    std::cout << "[PASS] Package A5: Exact analytical TTB (" << warn.ttb_sec << " s vs RK4 " << elapsed << " s).\n";

    // 4. Package B3: HAI 86-channel surgical quarantine (k=5 -> 94.19% uptime preserved)
    SurgicalSensorQuarantine q(86);
    std::array<float, 86> attr{};
    attr[3] = 0.9f; attr[12] = -0.8f; attr[25] = 0.7f; attr[50] = 0.6f; attr[77] = -0.5f;
    REQUIRE(q.quarantine_top_k(attr, 5) == 5);
    REQUIRE(q.quarantined_count() == 5);
    REQUIRE(q.is_quarantined(3) && q.is_quarantined(12) && q.is_quarantined(25) &&
            q.is_quarantined(50) && q.is_quarantined(77));
    REQUIRE(std::abs(q.uptime_pct() - 94.1860465) < 1e-4);

    std::array<float, 86> obs{}, base{}, masked{};
    obs.fill(10.0f);
    base.fill(1.0f);
    REQUIRE(q.mask_telemetry(obs, base, masked) == true);
    REQUIRE(masked[12] == 1.0f && masked[0] == 10.0f);
    std::cout << "[PASS] Package B3: 86ch surgical quarantine (k=5, uptime=" << q.uptime_pct() << "%).\n";

    return 0;
}