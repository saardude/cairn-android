/* Memory accesses for pure calculation functions of the sound library (tools/recomp/plain.txt): no ordering between threads and no traps on
 * unaligned addresses. Allowed because these functions only work on data that others hand over with ordered or atomic accesses before and after. */
#include "x86rt.h"
#ifndef RT_COPY8
#define RT_COPY8
/* rep movsb: byte by byte upwards, which only matters when the target starts inside the source */
RT_INLINE void rt_copy8(uint64_t *to, uint64_t *from, uint64_t *n) {
    if (*to - *from >= *n) memcpy((void *)*to, (const void *)*from, *n); else for (uint64_t i = 0; i < *n; i++) ((volatile uint8_t *)*to)[i] = ((volatile uint8_t *)*from)[i];
    *to += *n; *from += *n; *n = 0;
}
#endif
#if RT_TSO == 2
#define ld8 ld8s
#define ld16 ld16s
#define ld32 ld32s
#define ld64 ld64s
#define st8 st8s
#define st16 st16s
#define st32 st32s
#define st64 st64s
#endif
