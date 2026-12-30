// File: /home/kami/ics-guard/benchmarks/bench_apples_to_apples.cpp

#include "ics_guard/ics_guard.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <span>
#include <vector>

namespace {

inline void escape_u64(uint64_t val) noexcept {
    asm volatile("" : : "r"(val) : "memory");
}

// Minimal in-memory Modbus TCP syntax/bounds reference parser (no policy/register protection)
__attribute__((noinline)) uint8_t minimal_modbus_syntax_parse(
    std::span<const uint8_t> frame,
    uint16_t& out_addr) noexcept
{
    if (frame.size() < 8U) {
        return 1U;
    }
    const uint16_t proto_id = static_cast<uint16_t>((static_cast<uint16_t>(frame[2]) << 8U) | frame[3]);
    const uint16_t mbap_len = static_cast<uint16_t>((static_cast<uint16_t>(frame[4]) << 8U) | frame[5]);
    if (proto_id != 0x0000U || mbap_len < 2U || (static_cast<size_t>(mbap_len) + 6U) > frame.size()) {
        return 1U;
    }
    const uint8_t fc = frame[7];
    if (fc == 0x01U || fc == 0x02U || fc == 0x03U || fc == 0x04U) {
        out_addr = (frame.size() >= 10U)
                       ? static_cast<uint16_t>((static_cast<uint16_t>(frame[8]) << 8U) | frame[9])
                       : 0U;
        return 0U;
    }
    if (fc == 0x05U || fc == 0x06U || fc == 0x0FU || fc == 0x10U || fc == 0x17U) {
        out_addr = (frame.size() >= 10U)
                       ? static_cast<uint16_t>((static_cast<uint16_t>(frame[8]) << 8U) | frame[9])
                       : 0U;
        return 0U;
    }
    return 2U;
}

// Minimal in-memory IEC 60870-5-104 APCI/ASDU syntax/bounds reference parser (no telecontrol policy)
__attribute__((noinline)) uint8_t minimal_iec104_syntax_parse(
    std::span<const uint8_t> frame,
    uint8_t& out_type_id,
    uint8_t& out_cot) noexcept
{
    if (frame.size() < 6U || frame[0] != 0x68U) {
        return 1U;
    }
    const uint8_t apdu_len = frame[1];
    if (apdu_len < 4U || apdu_len > 253U) {
        return 1U;
    }
    const size_t total_len = static_cast<size_t>(apdu_len) + 2U;
    if (total_len > frame.size()) {
        return 1U;
    }
    if ((frame[2] & 0x01U) != 0U) {
        out_type_id = 0U;
        out_cot = 0U;
        return 0U;
    }
    if (total_len < 12U) {
        return 1U;
    }
    out_type_id = frame[6];
    out_cot = static_cast<uint8_t>(frame[8] & 0x3FU);
    return 0U;
}

struct BenchStats {
    double wall_ms{0.0};
    double mean_ns{0.0};
    double mpps{0.0};
    double p50_ns{0.0};
    double p95_ns{0.0};
    double p99_ns{0.0};
    uint64_t rejects{0};
};

template <typename Fn>
BenchStats run_bench(const std::vector<std::vector<uint8_t>>& corpus, Fn&& fn) {
    constexpr size_t WARMUP = 10'000;
    constexpr size_t WALL_ITERS = 1'000'000;
    constexpr size_t PCT_ITERS = 100'000;
    const size_t n = corpus.size();

    for (size_t i = 0; i < WARMUP; ++i) {
        escape_u64(fn(corpus[i & (n - 1U)]));
    }

    uint64_t reject_cnt = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t i = 0; i < WALL_ITERS; ++i) {
        const uint64_t r = fn(corpus[i & (n - 1U)]);
        if (r != 0ULL) {
            ++reject_cnt;
        }
        escape_u64(r);
    }
    const auto t1 = std::chrono::steady_clock::now();

    const double wall_ns = static_cast<double>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count());

    std::vector<double> samples;
    samples.reserve(PCT_ITERS);
    for (size_t i = 0; i < PCT_ITERS; ++i) {
        const uint64_t c0 = ics_guard::core::TscClock::rdtsc();
        const uint64_t r = fn(corpus[i & (n - 1U)]);
        const uint64_t c1 = ics_guard::core::TscClock::rdtsc();
        escape_u64(r);
        samples.push_back(ics_guard::core::TscClock::cycles_to_nanoseconds(c1 - c0));
    }
    std::sort(samples.begin(), samples.end());

    BenchStats st{};
    st.wall_ms = wall_ns / 1e6;
    st.mean_ns = wall_ns / static_cast<double>(WALL_ITERS);
    st.mpps = (static_cast<double>(WALL_ITERS) / (wall_ns / 1e9)) / 1e6;
    st.p50_ns = samples[(samples.size() * 50U) / 100U];
    st.p95_ns = samples[(samples.size() * 95U) / 100U];
    st.p99_ns = samples[(samples.size() * 99U) / 100U];
    st.rejects = reject_cnt;
    return st;
}

void print_row(const char* name, const BenchStats& st) {
    std::cout << "  " << std::left << std::setw(40) << name
              << std::right << std::fixed
              << std::setw(8) << std::setprecision(3) << st.wall_ms << " ms | "
              << std::setw(6) << std::setprecision(2) << st.mean_ns << " ns | "
              << std::setw(7) << std::setprecision(2) << st.mpps << " Mpps | "
              << std::setw(5) << std::setprecision(1) << st.p50_ns << " / "
              << std::setw(5) << std::setprecision(1) << st.p95_ns << " / "
              << std::setw(5) << std::setprecision(1) << st.p99_ns << " ns | "
              << "rej=" << st.rejects << "\n";
}

} // namespace

int main() {
    using ics_guard::GuardStatus;
    using ics_guard::pipeline::GuardEngine;
    using ics_guard::protocols::Iec104Validator;
    using ics_guard::protocols::ModbusTcpValidator;

    ics_guard::core::TscClock::calibrate();

    // 16-frame Modbus TCP mixed corpus (power-of-two size for fast & (n-1) indexing)
    const std::vector<std::vector<uint8_t>> modbus_corpus = {
        {0x00,0x01, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // valid read FC3
        {0x00,0x02, 0x00,0x00, 0x00,0x06, 0x01, 0x01, 0x00,0x10, 0x00,0x08}, // valid read FC1
        {0x00,0x03, 0x00,0x00, 0x00,0x06, 0x01, 0x02, 0x00,0x20, 0x00,0x02}, // valid read FC2
        {0x00,0x04, 0x00,0x00, 0x00,0x06, 0x01, 0x04, 0x00,0x05, 0x00,0x01}, // valid read FC4
        {0x00,0x05, 0x00,0x00, 0x00,0x06, 0x01, 0x06, 0x00,0x10, 0x00,0x55}, // blocked write (default policy)
        {0x00,0x06, 0x00,0x00, 0x00,0x06, 0x01, 0x05, 0x00,0x01, 0xFF,0x00}, // blocked coil write
        {0x00,0x07, 0x00,0x00, 0x00,0x06, 0x01, 0x08, 0x00,0x00, 0x00,0x00}, // illegal FC 0x08
        {0x00,0x08, 0x00,0x00, 0x00,0xFA, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // length-lie MBAP=250
        {0x00,0x09, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // valid read FC3
        {0x00,0x0A, 0x00,0x01, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // bad proto_id=1
        {0x00,0x0B, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // valid read FC3
        {0x00,0x0C, 0x00,0x00, 0x00,0x01},                                   // truncated < 8B
        {0x00,0x0D, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // valid read FC3
        {0x00,0x0E, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}, // valid read FC3
        {0x00,0x0F, 0x00,0x00, 0x00,0x06, 0x01, 0x10, 0x00,0x20, 0x00,0x02}, // blocked FC16
        {0x00,0x10, 0x00,0x00, 0x00,0x06, 0x01, 0x03, 0x00,0x00, 0x00,0x04}  // valid read FC3
    };

    // 16-frame IEC 60870-5-104 mixed corpus
    const std::vector<std::vector<uint8_t>> iec104_corpus = {
        {0x68,0x0E, 0x00,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x01,0x00,0x00, 0x00}, // valid Type1 M_SP_NA_1
        {0x68,0x0E, 0x02,0x00, 0x00,0x00, 0x1E, 0x01, 0x03, 0x00, 0x01,0x00, 0x02,0x00,0x00, 0x00}, // valid Type30
        {0x68,0x04, 0x07,0x00, 0x00,0x00},                                                         // valid U-frame STARTDT
        {0x68,0x04, 0x01,0x00, 0x02,0x00},                                                         // valid S-frame
        {0x68,0x0E, 0x04,0x00, 0x00,0x00, 0x2D, 0x01, 0x06, 0x00, 0x01,0x00, 0x0A,0x00,0x00, 0x01}, // blocked Type45 COT6 telecontrol
        {0x68,0x0E, 0x06,0x00, 0x00,0x00, 0x2E, 0x01, 0x06, 0x00, 0x01,0x00, 0x0B,0x00,0x00, 0x02}, // blocked Type46 COT6 telecontrol
        {0x68,0xC8, 0x00,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x01,0x00,0x00, 0x00}, // length-lie apdu_len=200
        {0x68,0x02, 0x07,0x00, 0x00,0x00},                                                         // invalid apdu_len=2
        {0x68,0x0E, 0x08,0x00, 0x00,0x00, 0x24, 0x01, 0x03, 0x00, 0x01,0x00, 0x03,0x00,0x00, 0x00}, // valid Type36
        {0x68,0x0E, 0x0A,0x00, 0x00,0x00, 0x0D, 0x01, 0x03, 0x00, 0x01,0x00, 0x04,0x00,0x00, 0x00}, // valid Type13
        {0x55,0x0E, 0x00,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x01,0x00,0x00, 0x00}, // wrong start byte
        {0x68,0x08, 0x00,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00},                                 // I-frame truncated ASDU
        {0x68,0x0E, 0x0C,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x05,0x00,0x00, 0x00}, // valid Type1
        {0x68,0x0E, 0x0E,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x06,0x00,0x00, 0x00}, // valid Type1
        {0x68,0x04, 0x43,0x00, 0x00,0x00},                                                         // valid U-frame TESTFR
        {0x68,0x0E, 0x10,0x00, 0x00,0x00, 0x01, 0x01, 0x03, 0x00, 0x01,0x00, 0x07,0x00,0x00, 0x00}  // valid Type1
    };

    const auto mb_min = run_bench(modbus_corpus, [](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        uint16_t addr = 0;
        const uint8_t st = minimal_modbus_syntax_parse(pkt, addr);
        return (static_cast<uint64_t>(addr) << 8U) | st;
    });
    // Wait: return 0 for PASS / non-zero for reject cleanly while escaping addr:
    const auto mb_min_clean = run_bench(modbus_corpus, [](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        uint16_t addr = 0;
        const uint8_t st = minimal_modbus_syntax_parse(pkt, addr);
        escape_u64(addr);
        return static_cast<uint64_t>(st);
    });
    (void)mb_min;

    const auto mb_val = run_bench(modbus_corpus, [](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        const GuardStatus st = ModbusTcpValidator::validate(pkt);
        return (st == GuardStatus::PASS) ? 0ULL : static_cast<uint64_t>(st);
    });

    GuardEngine mb_eng;
    const auto mb_eng_st = run_bench(modbus_corpus, [&mb_eng](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        const GuardStatus st = mb_eng.process_modbus(pkt);
        if (st != GuardStatus::PASS) {
            mb_eng.reset_airgap();
            return static_cast<uint64_t>(st);
        }
        return 0ULL;
    });

    const auto i104_min = run_bench(iec104_corpus, [](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        uint8_t tid = 0, cot = 0;
        const uint8_t st = minimal_iec104_syntax_parse(pkt, tid, cot);
        escape_u64(static_cast<uint64_t>(tid) | (static_cast<uint64_t>(cot) << 8U));
        return static_cast<uint64_t>(st);
    });

    const auto i104_val = run_bench(iec104_corpus, [](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        const GuardStatus st = Iec104Validator::validate(pkt);
        return (st == GuardStatus::PASS) ? 0ULL : static_cast<uint64_t>(st);
    });

    GuardEngine i104_eng;
    const auto i104_eng_st = run_bench(iec104_corpus, [&i104_eng](const std::vector<uint8_t>& pkt) noexcept -> uint64_t {
        const GuardStatus st = i104_eng.process_iec104(pkt);
        if (st != GuardStatus::PASS) {
            i104_eng.reset_airgap();
            return static_cast<uint64_t>(st);
        }
        return 0ULL;
    });

    std::cout << "====================================================================================================\n";
    std::cout << "  ICS-GUARD APPLES-TO-APPLES IN-MEMORY MICROBENCHMARK (1,000,000 MIXED CALLS @ -O3 -march=native)\n";
    std::cout << "  TSC Frequency: " << std::fixed << std::setprecision(3) << ics_guard::core::TscClock::ghz() << " GHz\n";
    std::cout << "  Note: Minimal C baselines perform syntax/bounds decode only (no libmodbus/lib60870 installed);\n";
    std::cout << "        ics-guard validators execute full semantic policies across libics_guard.so.\n";
    std::cout << "====================================================================================================\n";
    print_row("Modbus Minimal Syntax-Only (noinline)", mb_min_clean);
    print_row("ics-guard ModbusTcpValidator::validate", mb_val);
    print_row("ics-guard GuardEngine::process_modbus", mb_eng_st);
    std::cout << "----------------------------------------------------------------------------------------------------\n";
    print_row("IEC-104 Minimal Syntax-Only (noinline)", i104_min);
    print_row("ics-guard Iec104Validator::validate", i104_val);
    print_row("ics-guard GuardEngine::process_iec104", i104_eng_st);
    std::cout << "====================================================================================================\n";
    return 0;
}