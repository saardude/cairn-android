/* Test inputs and comparison shared by the PC and ARM accuracy harnesses: both must build identical inputs. */
#pragma once
#include <stdlib.h>
#include "x86rt.h"
/* fixed addresses for recordings, free on both Windows and Android (39-bit user space) */
#define FIX_IMG 0x200000000ull
#define FIX_ZONE 0x300000000ull
static uint64_t seed;
static uint64_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }
enum { DATA = 1 << 16, STACK = 1 << 18, ARENA = DATA + STACK };
static uint8_t *arena;
static uint64_t fpair(void) { float f[2]; for (int i = 0; i < 2; i++) { int64_t n = (int64_t)(rnd() % 200001) - 100000; f[i] = (float)n / (float)(1 << (rnd() % 16)); } uint64_t v; memcpy(&v, f, 8); return v; }
static uint64_t value(int ptrs) {
    unsigned k = rnd() % 100;
    if ((int)k < ptrs) return (uint64_t)arena + (rnd() % (DATA / 2) & ~15ull);
    k = rnd() % 5;
    return k == 0 ? rnd() % 16 : k == 1 ? fpair() : k == 2 ? rnd() : k == 3 ? rnd() % 100000 : 0;
}
static void make_input(uint32_t rva, int k, uint8_t *init, cpu *c0) {
    seed = 0x9E3779B97F4A7C15ull * (rva * 1000003ull + k + 1) | 1; rnd(); rnd();
    int ptrs = 20 + (k % 5) * 18;
    for (int i = 0; i < ARENA / 8; i++) ((uint64_t *)init)[i] = i < DATA / 8 ? value(ptrs) : 0;
    memset(c0, 0, sizeof *c0);
    for (int i = 0; i < 16; i++) { c0->r[i] = value(ptrs); c0->v[i].q[0] = fpair(); c0->v[i].q[1] = fpair(); }
    c0->r[4] = (uint64_t)arena + ARENA - 4096;
    for (int i = 0; i < 32; i++) *(uint64_t *)(init + ARENA - 4096 + 8 * i) = value(ptrs);
}
static int nan2(uint64_t a, uint64_t b) {      /* equal apart from the payload or sign of NaNs */
    double x, y; memcpy(&x, &a, 8); memcpy(&y, &b, 8); if (x != x && y != y) return 1;
    float f[2], g[2]; memcpy(f, &a, 8); memcpy(g, &b, 8);
    for (int i = 0; i < 2; i++) if ((uint32_t)(a >> 32 * i) != (uint32_t)(b >> 32 * i) && !(f[i] != f[i] && g[i] != g[i])) return 0;
    return 1;
}
/* one recorded run of the original: rec, then ndiff pairs of (index of 8-byte word in the arena, value) */
typedef struct { uint32_t rva, trial, fault, ndiff; uint64_t ret, r[16]; xmm v[16]; } rec;
typedef struct { uint64_t at, v; } rec_diff;
