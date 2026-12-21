// File: /home/kami/ics-guard/include/ics_guard/defense/cbf_certificate.hpp

#pragma once

#include "ics_guard/defense/cbf_safety_gate.hpp"
#include "ics_guard/defense/plant_ode.h"
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <openssl/evp.h>
#include <sstream>
#include <string>

namespace ics_guard::defense {

struct CbfVerificationBox {
    double temp_lo{65.0};
    double temp_hi{110.0};
    double u1_lo{0.0};      // heater_power lower bound
    double u1_hi{0.2};      // heater_power upper bound
    double u3_lo{0.1};      // valve_opening lower bound
    double u3_hi{1.0};      // valve_opening upper bound
    double max_temp_c{120.0};
    double alpha{0.5};
    double dt_sec{0.1};
};

struct CbfFormalCertificate {
    bool        certified{false};
    bool        gronwall_valid{false};
    bool        euler_stable{false};
    bool        interval_invariant{false};
    double      lower_bound_raw{0.0};
    double      ieee754_slack{0.0};
    double      lower_bound_sound{0.0};
    double      min_h0{0.0};
    double      euler_factor{0.0};
    std::string canonical_json;
    std::string sha256_hex;
};

class CbfCertificateEngine {
public:
    static std::string sha256_evp_hex(const std::string& payload) {
        unsigned char digest[EVP_MAX_MD_SIZE]{};
        unsigned int digest_len = 0;

        EVP_MD_CTX* ctx = EVP_MD_CTX_new();
        if (!ctx) return "";

        const bool ok =
            (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) == 1) &&
            (EVP_DigestUpdate(ctx, payload.data(), payload.size()) == 1) &&
            (EVP_DigestFinal_ex(ctx, digest, &digest_len) == 1);
        EVP_MD_CTX_free(ctx);

        if (!ok) return "";
        std::ostringstream ss;
        for (unsigned int i = 0; i < digest_len; ++i) {
            ss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(digest[i]);
        }
        return ss.str();
    }

    // Certifies forward invariance of plant_ode.c Nagumo barrier over the entire box
    // [temp_lo, temp_hi] x [u1_lo, u1_hi] x [u3_lo, u3_hi] with conservative IEEE-754 slack.
    [[nodiscard]] static CbfFormalCertificate certify_box(const CbfVerificationBox& b) {
        CbfFormalCertificate cert{};

        const bool finite_inputs =
            std::isfinite(b.temp_lo) && std::isfinite(b.temp_hi) &&
            std::isfinite(b.u1_lo)   && std::isfinite(b.u1_hi)   &&
            std::isfinite(b.u3_lo)   && std::isfinite(b.u3_hi)   &&
            std::isfinite(b.max_temp_c) && std::isfinite(b.alpha) && std::isfinite(b.dt_sec);

        if (!finite_inputs ||
            b.temp_lo > b.temp_hi ||
            b.u1_lo > b.u1_hi || b.u1_lo < 0.0 || b.u1_hi > 1.0 ||
            b.u3_lo > b.u3_hi || b.u3_lo < 0.0 || b.u3_hi > 1.0 ||
            b.alpha < 0.0 || b.dt_sec <= 0.0) {
            return cert;
        }

        // 1. Grönwall continuous invariance: h(t) >= h0 * exp(-alpha * t) >= 0 for h0 >= 0
        cert.min_h0 = b.max_temp_c - b.temp_hi;
        cert.gronwall_valid = (cert.min_h0 >= 0.0) && (b.alpha >= 0.0);

        // 2. Discrete Euler stability condition: 1 - alpha * dt >= 0 (alpha * dt <= 1)
        cert.euler_factor = 1.0 - (b.alpha * b.dt_sec);
        cert.euler_stable = std::isfinite(cert.euler_factor) && (cert.euler_factor >= 0.0);

        // 3. Exact closed-form interval minimum of h_dot + alpha * h:
        //    -5.0 * u1 + 0.1 * u3 + (0.05 - alpha) * T + (alpha * max_temp_c - 3.25)
        const double temp_coeff = 0.05 - b.alpha;
        const double t_worst = (temp_coeff >= 0.0) ? b.temp_lo : b.temp_hi;

        cert.lower_bound_raw =
            (-5.0 * b.u1_hi) +
            (0.1 * b.u3_lo) +
            (temp_coeff * t_worst) +
            ((b.alpha * b.max_temp_c) - 3.25);

        const double mag = 1.0 + std::abs(b.max_temp_c) + std::abs(b.temp_lo) +
                           std::abs(b.temp_hi) + std::abs(b.alpha * b.max_temp_c);
        cert.ieee754_slack = 1e-12 * mag;
        cert.lower_bound_sound = cert.lower_bound_raw - cert.ieee754_slack;

        cert.interval_invariant = std::isfinite(cert.lower_bound_sound) &&
                                  (cert.lower_bound_sound >= 0.0);

        cert.certified = cert.gronwall_valid && cert.euler_stable && cert.interval_invariant;

        std::ostringstream json;
        json << std::fixed << std::setprecision(9)
             << "{\n"
             << "  \"method\": \"analytical_interval_gronwall_euler_ieee754\",\n"
             << "  \"certified\": " << (cert.certified ? "true" : "false") << ",\n"
             << "  \"gronwall_valid\": " << (cert.gronwall_valid ? "true" : "false") << ",\n"
             << "  \"euler_stable\": " << (cert.euler_stable ? "true" : "false") << ",\n"
             << "  \"interval_invariant\": " << (cert.interval_invariant ? "true" : "false") << ",\n"
             << "  \"temp_range\": [" << b.temp_lo << ", " << b.temp_hi << "],\n"
             << "  \"u1_range\": [" << b.u1_lo << ", " << b.u1_hi << "],\n"
             << "  \"u3_range\": [" << b.u3_lo << ", " << b.u3_hi << "],\n"
             << "  \"max_temp_c\": " << b.max_temp_c << ",\n"
             << "  \"alpha\": " << b.alpha << ",\n"
             << "  \"dt_sec\": " << b.dt_sec << ",\n"
             << "  \"min_h0\": " << cert.min_h0 << ",\n"
             << "  \"euler_factor\": " << cert.euler_factor << ",\n"
             << "  \"lower_bound_sound\": " << cert.lower_bound_sound << "\n"
             << "}";

        cert.canonical_json = json.str();
        cert.sha256_hex = sha256_evp_hex(cert.canonical_json);
        return cert;
    }

    [[nodiscard]] static bool verify_certificate_integrity(const CbfFormalCertificate& cert) {
        if (cert.canonical_json.empty() || cert.sha256_hex.size() != 64) {
            return false;
        }
        return sha256_evp_hex(cert.canonical_json) == cert.sha256_hex;
    }
};

} // namespace ics_guard::defense