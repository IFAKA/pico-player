/* Four pixels at a time in one 32-bit word. On the Pico these are single
 * Cortex-M33 instructions; elsewhere the same sums in plain C, so the Mac
 * tests check the same code. */
#ifndef FAST_H
#define FAST_H
#include <string.h>
#include <stdint.h>
#define FI static inline __attribute__((always_inline))
#ifdef __ARM_FEATURE_DSP
#include <arm_acle.h>
/* Hot code runs from RAM: no waiting for the flash. */
#define HOT __attribute__((section(".time_critical.dec")))
#define HOT_DATA __attribute__((section(".time_critical.dec_table")))
#define EV(x) ((uint32_t)__uxtb16(x))
#define OD(x) ((uint32_t)__uxtb16(__ror(x, 8)))
#define SUB2(a, b) ((uint32_t)__ssub16(a, b))
#define ADD2(a, b) ((uint32_t)__sadd16(a, b))
#define SAT13(x) ((uint32_t)__usat16(x, 13))
#define SAT8(x) ((uint32_t)__usat(x, 8))
#else
#define HOT
#define HOT_DATA
#define EV(x) ((x) & 0x00ff00ffu)
#define OD(x) (((x) >> 8) & 0x00ff00ffu)
#define P2(h, l) (((uint32_t)(h) << 16) | ((uint32_t)(l) & 0xffff))
#define LO(x) ((int32_t)(int16_t)(x))
#define HI(x) ((int32_t)(int16_t)((x) >> 16))
FI int32_t satn(int32_t v, int32_t m) { return v < 0 ? 0 : v > m ? m : v; }
FI uint32_t SUB2(uint32_t a, uint32_t b) { return P2(HI(a) - HI(b), LO(a) - LO(b)); }
FI uint32_t ADD2(uint32_t a, uint32_t b) { return P2(HI(a) + HI(b), LO(a) + LO(b)); }
FI uint32_t SAT13(uint32_t a) { return P2(satn(HI(a), 8191), satn(LO(a), 8191)); }
#define SAT8(x) ((uint32_t)satn(x, 255))
#endif
FI uint32_t ld4(const void *p) { uint32_t v; memcpy(&v, p, 4); return v; }
FI void st4(void *p, uint32_t v) { memcpy(p, &v, 4); }
/* (a + b + 1) >> 1 in each byte */
FI uint32_t avg4(uint32_t a, uint32_t b)
{
    return (a | b) - (((a ^ b) & 0xfefefefeu) >> 1);
}
/* a - 5b + 20c + 20d - 5e + f + round, in both halves */
FI uint32_t tap2(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e,
                 uint32_t f, uint32_t round)
{
    uint32_t m = c + d, n = b + e;
    m += m << 2;
    return SUB2(a + f + round + (m << 2), n + (n << 2));
}
/* Half-way pixels between p[0] and p[s], four at once */
FI uint32_t half4(const uint8_t *p, int32_t s)
{
    uint32_t a = ld4(p - 2 * s), b = ld4(p - s), c = ld4(p), d = ld4(p + s),
             e = ld4(p + 2 * s), f = ld4(p + 3 * s);
    uint32_t v = SAT13(tap2(EV(a), EV(b), EV(c), EV(d), EV(e), EV(f), 0x00100010u));
    uint32_t w = SAT13(tap2(OD(a), OD(b), OD(c), OD(d), OD(e), OD(f), 0x00100010u));
    return ((v >> 5) & 0x00ff00ffu) | ((w << 3) & 0xff00ff00u);
}
#endif
