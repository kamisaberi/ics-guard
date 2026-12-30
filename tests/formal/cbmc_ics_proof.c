// File: /home/kami/ics-guard/tests/formal/cbmc_ics_proof.c
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __CPROVER
// Object-like macros expand inside glibc 2.43 C11 _Generic(..., double: __builtin_isfinite)(x)
static inline int cbmc_isfinite(double x) {
    return (x - x) == 0.0;
}
static inline int cbmc_isfinitef(float x) {
    return (x - x) == 0.0f;
}
static inline int cbmc_isfinitel(long double x) {
    return (x - x) == 0.0L;
}
#define __builtin_isfinite  cbmc_isfinite
#define __builtin_isfinitef cbmc_isfinitef
#define __builtin_isfinitel cbmc_isfinitel
#endif

// Directly verify production plant_ode.c under CBMC bounds/pointer/overflow checks
#include "../../src/defense/plant_ode.c"

#ifdef __CPROVER
extern uint8_t nondet_uint8(void);
extern uint16_t nondet_uint16(void);
extern size_t nondet_size_t(void);
extern bool nondet_bool(void);
#else
#include <assert.h>
#define __CPROVER_assume(x) do { if (!(x)) return 0; } while (0)
#define __CPROVER_assert(x, msg) assert(x)
static uint8_t nondet_uint8(void) { return 0; }
static uint16_t nondet_uint16(void) { return 0; }
static size_t nondet_size_t(void) { return 8; }
static bool nondet_bool(void) { return false; }
#endif

typedef enum {
    STATUS_PASS = 0,
    STATUS_REJECT_MALFORMED = 1,
    STATUS_REJECT_UNAUTH_WRITE = 2,
    STATUS_REJECT_ILLEGAL_FC = 3
} modbus_status_t;

static modbus_status_t verify_modbus_tcp_bounds(
    const uint8_t *frame,
    size_t len,
    bool allow_writes,
    uint16_t prot_start,
    uint16_t prot_end)
{
    const size_t MBAP_HEADER_LEN = 8U;
    if (frame == NULL || len < MBAP_HEADER_LEN) {
        return STATUS_REJECT_MALFORMED;
    }

    const uint16_t proto_id = (uint16_t)(((uint16_t)frame[2] << 8U) | frame[3]);
    const uint16_t mbap_len = (uint16_t)(((uint16_t)frame[4] << 8U) | frame[5]);
    if (proto_id != 0x0000U || mbap_len < 2U || ((size_t)mbap_len + 6U) > len) {
        return STATUS_REJECT_MALFORMED;
    }

    const uint8_t fc = frame[7];
    if (fc == 0x01U || fc == 0x02U || fc == 0x03U || fc == 0x04U) {
        return STATUS_PASS;
    }

    if (fc == 0x05U || fc == 0x06U || fc == 0x0FU || fc == 0x10U || fc == 0x17U) {
        if (!allow_writes) {
            return STATUS_REJECT_UNAUTH_WRITE;
        }
        if (len >= 10U) {
            const uint16_t addr = (uint16_t)(((uint16_t)frame[8] << 8U) | frame[9]);
            const uint16_t reg_num = (uint16_t)(40001U + (uint32_t)addr);
            if (reg_num >= prot_start && reg_num <= prot_end) {
                return STATUS_REJECT_UNAUTH_WRITE;
            }
        }
        return STATUS_PASS;
    }

    return STATUS_REJECT_ILLEGAL_FC;
}

int main(void)
{
    // 1. Symbolic Modbus TCP frame bounds + protected register invariance
    size_t len = nondet_size_t();
    __CPROVER_assume(len <= 64U);

    uint8_t buf[64];
    for (size_t i = 0; i < 64U; ++i) {
        buf[i] = nondet_uint8();
    }

    bool allow_writes = nondet_bool();
    uint16_t prot_start = 40000U;
    uint16_t prot_end = 40100U;

    modbus_status_t st = verify_modbus_tcp_bounds(buf, len, allow_writes, prot_start, prot_end);

    if (len < 8U) {
        __CPROVER_assert(st == STATUS_REJECT_MALFORMED, "Short frames must reject malformed");
    }
    if (len >= 10U && st == STATUS_PASS) {
        uint8_t fc = buf[7];
        bool is_write = (fc == 0x05U || fc == 0x06U || fc == 0x0FU || fc == 0x10U || fc == 0x17U);
        if (is_write) {
            __CPROVER_assert(allow_writes, "Writes cannot pass when allow_writes is false");
            uint16_t addr = (uint16_t)(((uint16_t)buf[8] << 8U) | buf[9]);
            uint16_t reg_num = (uint16_t)(40001U + (uint32_t)addr);
            __CPROVER_assert(!(reg_num >= prot_start && reg_num <= prot_end),
                             "Protected registers cannot pass write validation");
        }
    }

    // 2. Null-pointer, non-finite, and nominal safety verification on production plant_ode.c
    __CPROVER_assert(!plant_state_is_safe(NULL, 120.0, 2000.0, 200.0), "NULL state must be unsafe");
    __CPROVER_assert(!plant_cbf_check_invariance(NULL, NULL, 120.0, 1.0), "NULL CBF check must fail");

    plant_state_t bad_state = {NAN, 500.0, 100.0};
    plant_control_t ctrl = {0.5, 0.5, 0.5};
    __CPROVER_assert(!plant_state_is_safe(&bad_state, 120.0, 2000.0, 200.0), "NaN state must be unsafe");
    __CPROVER_assert(!plant_cbf_check_invariance(&bad_state, &ctrl, 120.0, 1.0), "NaN CBF must fail");

    plant_state_t safe_state = {80.0, 900.0, 100.0};
    plant_control_t max_cool = {0.0, 0.0, 1.0};
    __CPROVER_assert(plant_state_is_safe(&safe_state, 120.0, 2000.0, 200.0), "Nominal safe state passes");
    __CPROVER_assert(plant_cbf_check_invariance(&safe_state, &max_cool, 120.0, 1.0),
                     "Full cooling at 80C satisfies Nagumo invariance");

    return 0;
}