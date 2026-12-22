/* Memory accesses for functions known to make many unaligned ones (tools/recomp/unaligned.txt). Same ordering between threads as ld32 and
 * friends in x86rt.h, but an access that crosses 16 bytes is done with a barrier here instead of trapping, which costs microseconds. */
#include "x86rt.h"
#if RT_TSO == 2
#ifndef RT_UNALIGNED_H
#define RT_UNALIGNED_H
#define RT_MEMU(N, T) \
RT_INLINE T ld##N##u(uint64_t a) { if (__builtin_expect((a & 15) + sizeof(T) <= 16, 1)) return ld##N(a); T v; memcpy(&v, (const void *)a, sizeof v); __atomic_thread_fence(__ATOMIC_ACQUIRE); return v; } \
RT_INLINE void st##N##u(uint64_t a, T v) { if (__builtin_expect((a & 15) + sizeof(T) <= 16, 1)) { st##N(a, v); return; } __atomic_thread_fence(__ATOMIC_RELEASE); memcpy((void *)a, &v, sizeof v); }
RT_MEMU(16, uint16_t) RT_MEMU(32, uint32_t) RT_MEMU(64, uint64_t)
#endif
#define ld16 ld16u
#define ld32 ld32u
#define ld64 ld64u
#define st16 st16u
#define st32 st32u
#define st64 st64u
#endif
