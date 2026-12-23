// File: /home/kami/ics-guard/tests/test_century_dispatch.cpp

#include "sentinel/sdk/abi.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <initializer_list>
#include <iostream>
#include <limits>
#include <vector>

#define REQUIRE(cond)                                                            \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::cerr << "[FAIL] Line " << __LINE__ << ": " #cond << std::endl;  \
            return 1;                                                            \
        }                                                                        \
    } while (0)

namespace {
constexpr uint32_t kCartMagic = 0x54524143U;
constexpr uint32_t kMagicHvdc = 0x48564443U;
constexpr uint32_t kMagicSync = 0x53594E43U;

std::vector<uint8_t> make_cart_frame(uint16_t pillar_id,
                                     std::initializer_list<double> params,
                                     uint32_t declared_count = 0xFFFFFFFFU) {
    const uint32_t actual = static_cast<uint32_t>(params.size());
    const uint32_t hdr_count = (declared_count == 0xFFFFFFFFU) ? actual : declared_count;
    std::vector<uint8_t> buf(12U + static_cast<size_t>(actual) * sizeof(double), 0U);
    std::memcpy(buf.data(), &kCartMagic, 4U);
    std::memcpy(buf.data() + 4U, &pillar_id, 2U);
    std::memcpy(buf.data() + 8U, &hdr_count, 4U);
    size_t off = 12U;
    for (double v : params) {
        std::memcpy(buf.data() + off, &v, sizeof(double));
        off += sizeof(double);
    }
    return buf;
}

SentinelRawPacket wrap_pkt(const uint8_t* data, size_t len, uint8_t proto = 0U) {
    return SentinelRawPacket{data, len, 0ULL, 0U, 0x0800U, proto, 0U};
}
} // namespace

int main() {
    void* handle = dlopen(SENTINEL_PLUGIN_PATH, RTLD_NOW | RTLD_LOCAL);
    REQUIRE(handle != nullptr);

    using GetDescFn = const SentinelPluginDescriptor* (*)();
    auto get_desc = reinterpret_cast<GetDescFn>(dlsym(handle, "sentinel_plugin_get_descriptor"));
    REQUIRE(get_desc != nullptr);
    const SentinelPluginDescriptor* desc = get_desc();
    REQUIRE(desc != nullptr && desc->magic == SENTINEL_SDK_MAGIC);
    REQUIRE(desc->init_fn(nullptr) == 0);

    const double qnan = std::numeric_limits<double>::quiet_NaN();

    // 1. Owned P41 & P31 CART pass (score == 0)
    auto p41_ok = make_cart_frame(41U, {2.0, 0.01, 1.0});
    const auto r41_ok = desc->dissect_fn(&wrap_pkt(p41_ok.data(), p41_ok.size())[0]);
    (void)r41_ok;
    const SentinelRawPacket pkt41_ok = wrap_pkt(p41_ok.data(), p41_ok.size());
    const auto res41_ok = desc->dissect_fn(&pkt41_ok);
    REQUIRE(res41_ok.verdict == SENTINEL_VERDICT_PASS && res41_ok.threat_score == 0U);

    auto p31_ok = make_cart_frame(31U, {525.0, 0.2, 5.0, 0.1, 0.01});
    const SentinelRawPacket pkt31_ok = wrap_pkt(p31_ok.data(), p31_ok.size());
    const auto res31_ok = desc->dissect_fn(&pkt31_ok);
    REQUIRE(res31_ok.verdict == SENTINEL_VERDICT_PASS && res31_ok.threat_score == 0U);

    // 2. Owned breach, NaN, and insufficient params fail closed with rule_id == pillar_id
    auto p41_bad = make_cart_frame(41U, {8.5, 0.01, 1.0});
    const SentinelRawPacket pkt41_bad = wrap_pkt(p41_bad.data(), p41_bad.size());
    const auto res41_bad = desc->dissect_fn(&pkt41_bad);
    REQUIRE(res41_bad.verdict == SENTINEL_VERDICT_KERNEL_DROP && res41_bad.rule_id == 41U);

    auto p41_nan = make_cart_frame(41U, {qnan, 0.01, 1.0});
    const SentinelRawPacket pkt41_nan = wrap_pkt(p41_nan.data(), p41_nan.size());
    const auto res41_nan = desc->dissect_fn(&pkt41_nan);
    REQUIRE(res41_nan.verdict == SENTINEL_VERDICT_KERNEL_DROP && res41_nan.rule_id == 41U);

    auto p41_short = make_cart_frame(41U, {2.0});
    const SentinelRawPacket pkt41_short = wrap_pkt(p41_short.data(), p41_short.size());
    const auto res41_short = desc->dissect_fn(&pkt41_short);
    REQUIRE(res41_short.verdict == SENTINEL_VERDICT_KERNEL_DROP && res41_short.rule_id == 41U);

    auto p31_nan = make_cart_frame(31U, {qnan, 0.2, 5.0, 0.1, 0.01});
    const SentinelRawPacket pkt31_nan = wrap_pkt(p31_nan.data(), p31_nan.size());
    const auto res31_nan = desc->dissect_fn(&pkt31_nan);
    REQUIRE(res31_nan.verdict == SENTINEL_VERDICT_KERNEL_DROP && res31_nan.rule_id == 31U);

    // 3. Foreign CART pillars pass through silently
    for (const auto& foreign : {make_cart_frame(92U, {-5.0}),
                                make_cart_frame(49U, {1500.0, 1.0, 1.0}),
                                make_cart_frame(25U, {100.0, 20.0})}) {
        const SentinelRawPacket pf = wrap_pkt(foreign.data(), foreign.size());
        REQUIRE(desc->dissect_fn(&pf).verdict == SENTINEL_VERDICT_PASS);
    }

    // 4. Malformed CART frames fail closed
    const std::array<uint8_t, 4> trunc_cart = {0x43, 0x41, 0x52, 0x54};
    const SentinelRawPacket pt = wrap_pkt(trunc_cart.data(), trunc_cart.size());
    REQUIRE(desc->dissect_fn(&pt).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    auto id_zero = make_cart_frame(0U, {1.0});
    const SentinelRawPacket pz = wrap_pkt(id_zero.data(), id_zero.size());
    REQUIRE(desc->dissect_fn(&pz).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    auto id_101 = make_cart_frame(101U, {1.0});
    const SentinelRawPacket p101 = wrap_pkt(id_101.data(), id_101.size());
    REQUIRE(desc->dissect_fn(&p101).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    auto cnt_9 = make_cart_frame(41U, {1.0}, 9U);
    const SentinelRawPacket pc9 = wrap_pkt(cnt_9.data(), cnt_9.size());
    REQUIRE(desc->dissect_fn(&pc9).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    auto short_payload = make_cart_frame(41U, {2.0, 0.01}, 3U);
    const SentinelRawPacket psp = wrap_pkt(short_payload.data(), short_payload.size());
    REQUIRE(desc->dissect_fn(&psp).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    // 5. Legacy HVDC (P31) & SYNC (P41) frames preserved
    std::array<uint8_t, 28> sync_ok{};
    std::memcpy(sync_ok.data(), &kMagicSync, 4U);
    const double s_ok[3] = {2.0, 0.01, 1.0};
    std::memcpy(sync_ok.data() + 4U, s_ok, sizeof(s_ok));
    const SentinelRawPacket psok = wrap_pkt(sync_ok.data(), sync_ok.size(), 17U);
    REQUIRE(desc->dissect_fn(&psok).verdict == SENTINEL_VERDICT_PASS);

    std::array<uint8_t, 28> sync_bad{};
    std::memcpy(sync_bad.data(), &kMagicSync, 4U);
    const double s_bad[3] = {8.5, 0.01, 1.0};
    std::memcpy(sync_bad.data() + 4U, s_bad, sizeof(s_bad));
    const SentinelRawPacket psbad = wrap_pkt(sync_bad.data(), sync_bad.size(), 17U);
    const auto rsbad = desc->dissect_fn(&psbad);
    REQUIRE(rsbad.verdict == SENTINEL_VERDICT_KERNEL_DROP && rsbad.rule_id == 0x0041U);

    const std::array<uint8_t, 4> sync_trunc = {'S', 'Y', 'N', 'C'};
    const SentinelRawPacket pstr = wrap_pkt(sync_trunc.data(), sync_trunc.size(), 17U);
    REQUIRE(desc->dissect_fn(&pstr).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    std::array<uint8_t, 44> hvdc_ok{};
    std::memcpy(hvdc_ok.data(), &kMagicHvdc, 4U);
    const double h_ok[5] = {525.0, 0.2, 5.0, 0.1, 0.01};
    std::memcpy(hvdc_ok.data() + 4U, h_ok, sizeof(h_ok));
    const SentinelRawPacket phok = wrap_pkt(hvdc_ok.data(), hvdc_ok.size(), 17U);
    REQUIRE(desc->dissect_fn(&phok).verdict == SENTINEL_VERDICT_PASS);

    std::array<uint8_t, 44> hvdc_nan = hvdc_ok;
    std::memcpy(hvdc_nan.data() + 4U, &qnan, sizeof(double));
    const SentinelRawPacket phnan = wrap_pkt(hvdc_nan.data(), hvdc_nan.size(), 17U);
    const auto rhnan = desc->dissect_fn(&phnan);
    REQUIRE(rhnan.verdict == SENTINEL_VERDICT_KERNEL_DROP && rhnan.rule_id == 0x0031U);

    const std::array<uint8_t, 4> hvdc_trunc = {'H', 'V', 'D', 'C'};
    const SentinelRawPacket phtr = wrap_pkt(hvdc_trunc.data(), hvdc_trunc.size(), 17U);
    REQUIRE(desc->dissect_fn(&phtr).verdict == SENTINEL_VERDICT_KERNEL_DROP);

    // 6. < 120 ns SLA benchmark over 100,000 frames
    constexpr int kIters = 100000;
    uint32_t sink = 0U;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kIters; ++i) {
        sink += static_cast<uint32_t>(desc->dissect_fn(&pkt41_ok).verdict);
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double mean_ns = std::chrono::duration<double, std::nano>(t1 - t0).count() / static_cast<double>(kIters);

    std::cout << "[ics-guard] Century P41 dispatch mean: " << mean_ns << " ns/frame (sink=" << sink << ")\n";
    REQUIRE(sink == 0U && mean_ns < 120.0);

    desc->shutdown_fn();
    dlclose(handle);
    return 0;
}
