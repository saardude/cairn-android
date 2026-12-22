/* Runtime support for C produced by tools/recomp/x64toc.py.
 *
 * Guest pointers are host pointers. A translated function is `void f_<rva>(cpu *c)`.
 * Flags are locals of each function (Win64 code never passes flags across calls), so the
 * C compiler removes the ones nobody reads. AF is not modelled: no translated instruction reads it.
 */
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

typedef union {
    uint8_t b[16]; int8_t sb[16]; uint16_t w[8]; int16_t sw[8];
    uint32_t u[4]; int32_t i[4]; uint64_t q[2]; int64_t sq[2]; float f[4]; double d[2];
} xmm;

typedef struct cpu {
    uint64_t r[16];              /* rax rcx rdx rbx rsp rbp rsi rdi r8..r15 */
    xmm v[16];
    uint64_t gs_base;            /* address of the emulated Windows TEB */
    struct rt_frame *frames;     /* live translated functions that have catch blocks, innermost first */
    struct rt_bridge *bridges;   /* used by unwind.c */
    uint32_t resume;             /* where the frame being resumed continues */
} cpu;

/* Functions with catch blocks remember where they are, so that unwind.c can resume in the middle of them.
 * rt_setjmp takes c only so that the compiler reloads the guest registers after it. */
typedef struct rt_frame { uint64_t jb[32]; struct rt_frame *prev; uint64_t rsp; } rt_frame;
int rt_setjmp(uint64_t *jb, cpu *c) __attribute__((returns_twice));
_Noreturn void rt_longjmp(uint64_t *jb);
#define RT_EH_ENTER(c) rt_frame eh; eh.prev = (c)->frames; eh.rsp = (c)->r[4]; (c)->frames = &eh; if (rt_setjmp(eh.jb, c))
#define RT_EH_RETURN(c) do { (c)->frames = eh.prev; return; } while (0)

/* Where the guest image is. With RT_IMG_SYMS it is part of the library, one symbol per megabyte: the compiler folds offsets below 1 MB
 * into the instruction, so most accesses to the game's own data need two instructions and no extra load. IMG itself is opaque to the
 * compiler, which could otherwise assume that it never overlaps those symbols. */
#if RT_IMG_SYMS
#  define RT_SEG(h) extern uint8_t guest_img_##h[1 << 20] __attribute__((visibility("hidden")));
#  define RT_SEGS(h) RT_SEG(h##0) RT_SEG(h##1) RT_SEG(h##2) RT_SEG(h##3) RT_SEG(h##4) RT_SEG(h##5) RT_SEG(h##6) RT_SEG(h##7) \
    RT_SEG(h##8) RT_SEG(h##9) RT_SEG(h##a) RT_SEG(h##b) RT_SEG(h##c) RT_SEG(h##d) RT_SEG(h##e) RT_SEG(h##f)
RT_SEGS(0) RT_SEGS(1) RT_SEGS(2) RT_SEGS(3) RT_SEGS(4) RT_SEGS(5) RT_SEGS(6) RT_SEGS(7)
static inline __attribute__((always_inline, unused, const)) uint8_t *rt_img(void) { uint8_t *p; __asm__("adrp %0, guest_img\n add %0, %0, :lo12:guest_img" : "=r"(p)); return p; }
#  define IMG rt_img()
#  define IMG_AT(rva, mb, off) ((uint64_t)(guest_img_##mb + off))
#else
extern uint8_t *IMG;
#  define IMG_AT(rva, mb, off) ((uint64_t)(IMG + rva))
#endif
void rt_dispatch(cpu *c, uint64_t target);          /* indirect call or tail jump */
void rt_trap(cpu *c, uint32_t rva, const char *why);/* int3, ud2, unsupported instruction */
void rt_cpuid(cpu *c);

/* debug hook at the start of every translated function */
#ifdef RT_TRACE
extern _Thread_local uint32_t rt_ring[256]; extern _Thread_local uint8_t rt_ringpos;
#  define RT_ENTER(c, rva) (rt_ring[rt_ringpos++] = (rva))
#else
#  define RT_ENTER(c, rva) ((void)0)
#endif

#define RT_INLINE static inline __attribute__((always_inline, unused))

/* ---- memory. RT_TSO=1 keeps x86 ordering between threads on ARM (load-acquire/store-release). */
#ifndef RT_TSO
#  if defined(__aarch64__)
#    define RT_TSO 1
#  else
#    define RT_TSO 0
#  endif
#endif
/* RT_STRICT_LOADS=1 (tests): keep reads whose result is unused, so that they still fault like the original */
#if RT_STRICT_LOADS
#  define RT_TOUCH(a) ((void)*(const volatile uint8_t *)(a))
#else
#  define RT_TOUCH(a) ((void)0)
#endif
#define RT_MEM(N, T) \
RT_INLINE T ld##N(uint64_t a) { T v; RT_TOUCH(a); memcpy(&v, (const void *)a, sizeof v); if (RT_TSO) __atomic_thread_fence(__ATOMIC_ACQUIRE); return v; } \
RT_INLINE void st##N(uint64_t a, T v) { if (RT_TSO) __atomic_thread_fence(__ATOMIC_RELEASE); memcpy((void *)a, &v, sizeof v); }
#define RT_MEMS(N, T) \
RT_INLINE T ld##N##s(uint64_t a) { T v; RT_TOUCH(a); memcpy(&v, (const void *)a, sizeof v); return v; } \
RT_INLINE void st##N##s(uint64_t a, T v) { memcpy((void *)a, &v, sizeof v); }
/* RT_TSO=2: single load-acquire/store-release instructions (ARMv8.3 RCPC). Accesses that cross 16 bytes trap
 * and need a fix-up handler; 128-bit accesses are left unordered. */
#define RT_MEMA(N, T) \
RT_INLINE T ld##N(uint64_t a) { RT_TOUCH(a); return __atomic_load_n((const T *)a, __ATOMIC_ACQUIRE); } \
RT_INLINE void st##N(uint64_t a, T v) { __atomic_store_n((T *)a, v, __ATOMIC_RELEASE); }
RT_MEMS(8, uint8_t) RT_MEMS(16, uint16_t) RT_MEMS(32, uint32_t) RT_MEMS(64, uint64_t) RT_MEMS(128, xmm)
#if RT_TSO == 2
RT_MEMA(8, uint8_t) RT_MEMA(16, uint16_t) RT_MEMA(32, uint32_t) RT_MEMA(64, uint64_t)
RT_INLINE xmm ld128(uint64_t a) { return ld128s(a); }
RT_INLINE void st128(uint64_t a, xmm v) { st128s(a, v); }
#else
RT_MEM(8, uint8_t) RT_MEM(16, uint16_t) RT_MEM(32, uint32_t) RT_MEM(64, uint64_t) RT_MEM(128, xmm)
#endif
/* the guest stack is private to its thread in practice: no ordering needed */
RT_INLINE void push64(cpu *c, uint64_t v) { c->r[4] -= 8; memcpy((void *)c->r[4], &v, 8); }
RT_INLINE uint64_t pop64(cpu *c) { uint64_t v; memcpy(&v, (void *)c->r[4], 8); c->r[4] += 8; return v; }

/* ---- flags */
#define FLAGS uint8_t cf = 0, zf = 0, sf = 0, of = 0, pf = 0; (void)cf; (void)zf; (void)sf; (void)of; (void)pf
RT_INLINE uint8_t parity(uint8_t v) { return !(__builtin_popcount(v) & 1); }
#define SZP(N, r) (zf = (uint##N##_t)(r) == 0, sf = ((uint##N##_t)(r) >> (N - 1)) & 1, pf = parity((uint8_t)(r)))
#define F_ADD(N, r, a, b) (cf = (uint##N##_t)(r) < (uint##N##_t)(a), of = ((((a) ^ (r)) & ((b) ^ (r))) >> (N - 1)) & 1, SZP(N, r))
#define F_ADC(N, r, a, b, ci) (cf = (ci) ? (uint##N##_t)(r) <= (uint##N##_t)(a) : (uint##N##_t)(r) < (uint##N##_t)(a), of = ((((a) ^ (r)) & ((b) ^ (r))) >> (N - 1)) & 1, SZP(N, r))
#define F_SUB(N, r, a, b) (cf = (uint##N##_t)(a) < (uint##N##_t)(b), of = ((((a) ^ (b)) & ((a) ^ (r))) >> (N - 1)) & 1, SZP(N, r))
#define F_SBB(N, r, a, b, ci) (cf = (ci) ? (uint##N##_t)(a) <= (uint##N##_t)(b) : (uint##N##_t)(a) < (uint##N##_t)(b), of = ((((a) ^ (b)) & ((a) ^ (r))) >> (N - 1)) & 1, SZP(N, r))
#define F_LOGIC(N, r) (cf = 0, of = 0, SZP(N, r))
#define F_INC(N, r) (of = (uint##N##_t)(r) == (uint##N##_t)(1ull << (N - 1)), SZP(N, r))
#define F_DEC(N, r) (of = (uint##N##_t)(r) == (uint##N##_t)((1ull << (N - 1)) - 1), SZP(N, r))

/* shifts: a count of zero leaves every flag alone */
#define RT_SHIFT(N, T, ST, MASK) \
RT_INLINE T shl##N(T a, unsigned n, uint8_t *cf, uint8_t *of, uint8_t *zf, uint8_t *sf, uint8_t *pf) { \
    n &= MASK; if (!n) return a; T r = n < N ? (T)(a << n) : 0; *cf = n <= N ? (a >> (N - n)) & 1 : 0; \
    *of = ((r >> (N - 1)) & 1) ^ *cf; *zf = r == 0; *sf = (r >> (N - 1)) & 1; *pf = parity((uint8_t)r); return r; } \
RT_INLINE T shr##N(T a, unsigned n, uint8_t *cf, uint8_t *of, uint8_t *zf, uint8_t *sf, uint8_t *pf) { \
    n &= MASK; if (!n) return a; T r = n < N ? (T)(a >> n) : 0; *cf = n <= N ? (a >> (n - 1)) & 1 : 0; \
    *of = (a >> (N - 1)) & 1; *zf = r == 0; *sf = (r >> (N - 1)) & 1; *pf = parity((uint8_t)r); return r; } \
RT_INLINE T sar##N(T a, unsigned n, uint8_t *cf, uint8_t *of, uint8_t *zf, uint8_t *sf, uint8_t *pf) { \
    n &= MASK; if (!n) return a; unsigned k = n < N ? n : N - 1; T r = (T)((ST)a >> k); \
    *cf = n < N ? (a >> (n - 1)) & 1 : (a >> (N - 1)) & 1; \
    *of = 0; *zf = r == 0; *sf = (r >> (N - 1)) & 1; *pf = parity((uint8_t)r); return r; } \
RT_INLINE T rol##N(T a, unsigned n, uint8_t *cf, uint8_t *of) { \
    if (!(n & MASK)) return a; n &= N - 1; T r = n ? (T)((a << n) | (a >> (N - n))) : a; *cf = r & 1; *of = ((r >> (N - 1)) & 1) ^ *cf; return r; } \
RT_INLINE T ror##N(T a, unsigned n, uint8_t *cf, uint8_t *of) { \
    if (!(n & MASK)) return a; n &= N - 1; T r = n ? (T)((a >> n) | (a << (N - n))) : a; *cf = (r >> (N - 1)) & 1; *of = ((r >> (N - 1)) ^ (r >> (N - 2))) & 1; return r; }
RT_SHIFT(8, uint8_t, int8_t, 31) RT_SHIFT(16, uint16_t, int16_t, 31)
RT_SHIFT(32, uint32_t, int32_t, 31) RT_SHIFT(64, uint64_t, int64_t, 63)
#define RT_SHIFTD(N, T, MASK) \
RT_INLINE T shld##N(T a, T b, unsigned n, uint8_t *cf, uint8_t *of, uint8_t *zf, uint8_t *sf, uint8_t *pf) { \
    n &= MASK; if (!n) return a; T r = (T)((a << n) | (b >> (N - n))); *cf = (a >> (N - n)) & 1; \
    *of = ((r ^ a) >> (N - 1)) & 1; *zf = r == 0; *sf = (r >> (N - 1)) & 1; *pf = parity((uint8_t)r); return r; } \
RT_INLINE T shrd##N(T a, T b, unsigned n, uint8_t *cf, uint8_t *of, uint8_t *zf, uint8_t *sf, uint8_t *pf) { \
    n &= MASK; if (!n) return a; T r = (T)((a >> n) | (b << (N - n))); *cf = (a >> (n - 1)) & 1; \
    *of = ((r ^ a) >> (N - 1)) & 1; *zf = r == 0; *sf = (r >> (N - 1)) & 1; *pf = parity((uint8_t)r); return r; }
RT_SHIFTD(32, uint32_t, 31) RT_SHIFTD(64, uint64_t, 63)

/* ---- float to int: x86 gives the "integer indefinite" value for NaN and overflow; ARM saturates */
RT_INLINE uint32_t cvt_i32(double v) { return v >= -2147483648.0 && v < 2147483648.0 ? (uint32_t)(int32_t)v : 0x80000000u; }
RT_INLINE uint32_t cvtt_i32(double v) { return v > -2147483649.0 && v < 2147483648.0 ? (uint32_t)(int32_t)v : 0x80000000u; }
RT_INLINE uint64_t cvtt_i64(double v) { return v >= -9223372036854775808.0 && v < 9223372036854775808.0 ? (uint64_t)(int64_t)v : 0x8000000000000000ull; }

/* ---- SSE min/max return the second operand when unordered or equal */
#define SSE_MIN(a, b) ((a) < (b) ? (a) : (b))
#define SSE_MAX(a, b) ((a) > (b) ? (a) : (b))
RT_INLINE uint16_t sat_u16(int32_t v) { return v < 0 ? 0 : v > 65535 ? 65535 : (uint16_t)v; }
RT_INLINE int16_t sat_s16(int32_t v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : (int16_t)v; }
RT_INLINE uint8_t sat_u8(int32_t v) { return v < 0 ? 0 : v > 255 ? 255 : (uint8_t)v; }
RT_INLINE int8_t sat_s8(int32_t v) { return v < -128 ? -128 : v > 127 ? 127 : (int8_t)v; }
RT_INLINE float rt_roundf(float v, int m) { switch (m & 7) { case 0: return __builtin_rintf(v); case 1: return __builtin_floorf(v); case 2: return __builtin_ceilf(v); case 3: return __builtin_truncf(v); default: return __builtin_rintf(v); } }
RT_INLINE double rt_round(double v, int m) { switch (m & 7) { case 0: return __builtin_rint(v); case 1: return __builtin_floor(v); case 2: return __builtin_ceil(v); case 3: return __builtin_trunc(v); default: return __builtin_rint(v); } }
/* predicates 0..7 of cmpss/cmpps/cmpsd/cmppd */
#define SSE_CMP(p, a, b) ((p) == 0 ? (a) == (b) : (p) == 1 ? (a) < (b) : (p) == 2 ? (a) <= (b) : (p) == 3 ? ((a) != (a) || (b) != (b)) : \
    (p) == 4 ? !((a) == (b)) : (p) == 5 ? !((a) < (b)) : (p) == 6 ? !((a) <= (b)) : !((a) != (a) || (b) != (b)))
RT_INLINE uint8_t rt_cas128(uint64_t p, unsigned __int128 *e, unsigned __int128 n) {
#if defined(__x86_64__)
    uint8_t z; uint64_t lo = (uint64_t)*e, hi = (uint64_t)(*e >> 64);
    __asm__ volatile("lock cmpxchg16b %1" : "=@ccz"(z), "+m"(*(unsigned __int128 *)p), "+a"(lo), "+d"(hi) : "b"((uint64_t)n), "c"((uint64_t)(n >> 64)) : "memory");
    *e = ((unsigned __int128)hi << 64) | lo; return z;
#else
    return __atomic_compare_exchange_n((unsigned __int128 *)p, e, n, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
#endif
}
