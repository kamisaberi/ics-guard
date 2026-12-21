// File: /home/kami/ics-guard/tests/test_cbf_certificate_p02.cpp

#include "ics_guard/defense/cbf_certificate.hpp"
#include "ics_guard/defense/cbf_safety_gate.hpp"
#include <cmath>
#include <iostream>
#include <limits>
#include <string>

#define REQUIRE(cond)                                                              \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " #cond << std::endl;   \
            return 1;                                                              \
        }                                                                          \
    } while (0)

int main() {
    using ics_guard::defense::CbfCertificateEngine;
    using ics_guard::defense::CbfSafetyGate;
    using ics_guard::defense::CbfSafetyLimits;
    using ics_guard::defense::CbfVerificationBox;

    std::cout << "========================================================\n"
              << "  ICS-GUARD PILLAR P02 FORMAL CBF CERTIFICATION SUITE\n"
              << "========================================================\n";

    // 1. Certified safe regime (alpha = 0.5 > 0.05 -> worst case at temp_hi = 110.0)
    CbfVerificationBox safe_box{};
    safe_box.temp_lo = 65.0;
    safe_box.temp_hi = 110.0;
    safe_box.u1_lo = 0.0;
    safe_box.u1_hi = 1.0;
    safe_box.u3_lo = 0.0;
    safe_box.u3_hi = 1.0;
    safe_box.max_temp_c = 120.0;
    safe_box.alpha = 0.5;
    safe_box.dt_sec = 0.1; // alpha * dt = 0.05 <= 1.0

    const auto c_safe = CbfCertificateEngine::certify_box(safe_box);
    REQUIRE(c_safe.certified == true);
    REQUIRE(c_safe.gronwall_valid == true);
    REQUIRE(c_safe.euler_stable == true);
    REQUIRE(c_safe.interval_invariant == true);
    REQUIRE(c_safe.lower_bound_sound > 0.0);
    REQUIRE(c_safe.sha256_hex.size() == 64);
    REQUIRE(CbfCertificateEngine::verify_certificate_integrity(c_safe) == true);

    // Exhaustive grid consistency check against runtime plant_cbf_check_invariance()
    size_t checked = 0;
    for (int ti = 0; ti <= 10; ++ti) {
        const double temp = safe_box.temp_lo + (safe_box.temp_hi - safe_box.temp_lo) * (ti / 10.0);
        for (int u1i = 0; u1i <= 10; ++u1i) {
            const double u1 = u1i / 10.0;
            for (int u3i = 0; u3i <= 10; ++u3i) {
                const double u3 = u3i / 10.0;
                const plant_state_t st{temp, 1200.0, 100.0};
                const plant_control_t ctrl{u1, 0.5, u3};
                REQUIRE(plant_cbf_check_invariance(&st, &ctrl, safe_box.max_temp_c, safe_box.alpha) == true);
                ++checked;
            }
        }
    }
    REQUIRE(checked == 1331);

    // 2. Tamper rejection (1-byte flip invalidates SHA-256 certificate digest)
    auto tampered = c_safe;
    tampered.canonical_json[tampered.canonical_json.find("true")] = 'f';
    REQUIRE(CbfCertificateEngine::verify_certificate_integrity(tampered) == false);

    // 3. alpha < 0.05 sign-switch regime (worst case at temp_lo)
    CbfVerificationBox low_alpha = safe_box;
    low_alpha.alpha = 0.02; // 0.05 - 0.02 = +0.03 > 0 -> worst case at temp_lo = 65.0
    low_alpha.u1_hi = 0.2;
    const auto c_low_alpha = CbfCertificateEngine::certify_box(low_alpha);
    REQUIRE(c_low_alpha.certified == true);

    // 4. Degenerate alpha == 0.05 regime (constant in T)
    CbfVerificationBox eq_alpha = safe_box;
    eq_alpha.alpha = 0.05;
    eq_alpha.u1_hi = 0.2;
    const auto c_eq_alpha = CbfCertificateEngine::certify_box(eq_alpha);
    REQUIRE(c_eq_alpha.certified == true);

    // 5. Unsafe control regime rejected cleanly (u1=1.0 at T=119.5C, alpha=0.5)
    CbfVerificationBox unsafe_box = safe_box;
    unsafe_box.temp_hi = 119.5;
    unsafe_box.u1_hi = 1.0;
    const auto c_unsafe = CbfCertificateEngine::certify_box(unsafe_box);
    REQUIRE(c_unsafe.certified == false);
    REQUIRE(c_unsafe.gronwall_valid == true);
    REQUIRE(c_unsafe.interval_invariant == false);

    // Confirm Package B2 analytical projection recovers feasibility at T=119.5C
    const plant_state_t edge_st{119.5, 1200.0, 100.0};
    const plant_control_t bad_ctrl{1.0, 0.5, 0.0};
    const auto rec = CbfSafetyGate::project_safe_control(edge_st, bad_ctrl, CbfSafetyLimits{120.0, 2800.0, 150.0, 0.5});
    REQUIRE(rec.initial_status == ics_guard::GuardStatus::REJECT_CBF_INVARIANCE_BREACH);
    REQUIRE(rec.feasible == true);

    // 6. Discrete Euler instability rejected (alpha * dt = 1.5 > 1.0)
    CbfVerificationBox euler_bad = safe_box;
    euler_bad.dt_sec = 3.0;
    const auto c_euler = CbfCertificateEngine::certify_box(euler_bad);
    REQUIRE(c_euler.certified == false);
    REQUIRE(c_euler.euler_stable == false);

    // 7. Non-finite / inverted intervals rejected cleanly
    CbfVerificationBox nan_box = safe_box;
    nan_box.temp_hi = std::numeric_limits<double>::quiet_NaN();
    REQUIRE(CbfCertificateEngine::certify_box(nan_box).certified == false);

    CbfVerificationBox inv_box = safe_box;
    inv_box.temp_lo = 115.0;
    inv_box.temp_hi = 80.0;
    REQUIRE(CbfCertificateEngine::certify_box(inv_box).certified == false);

    // 8. Unsafe state box (temp_hi > max_temp_c) fails Grönwall check
    CbfVerificationBox breach_box = safe_box;
    breach_box.temp_hi = 125.0;
    const auto c_breach = CbfCertificateEngine::certify_box(breach_box);
    REQUIRE(c_breach.certified == false);
    REQUIRE(c_breach.gronwall_valid == false);

    std::cout << "[PASS] Pillar P02: Interval proof (1,331 grid checks), alpha sign regimes, "
              << "Euler stability, B2 recovery & SHA-256 tamper rejection verified.\n";
    return 0;
}