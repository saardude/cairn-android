/* Waking threads without the kernel. Included by engine_android.c.
 *
 * The engine hands small jobs to five helper threads. A helper without work goes to sleep at once, and most of these sleeps last 16 to 64 millionths of a second:
 * the main thread woke somebody 445 times in every frame, 5 millionths each, 2.2 of its 28 ms while climbing. Fewer helpers did not help.
 * Here a helper first waits up to WAKE_NEAR for the number it would sleep on to change. It does not run in circles: the processor's "wait for event" stops the core
 * until that piece of memory is written to (or its own clock ticks, about every tenth of a millisecond). Who changes the number while nobody sleeps on it does
 * not have to call the kernel at all.
 *   How a wake-up cannot get lost: a sleeper counts itself first, then the kernel compares the number again before it sleeps. A waker has changed the number before
 * it looks at the count. One of the two always sees the other. Places share a count if they fall together, which only costs a call too many.
 * CAIRN_WAKE=0 leaves everything to the kernel. */
#include <errno.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <time.h>
enum { WAKE_PLACES = 4096 }; static struct { volatile int asleep; } wake_at[WAKE_PLACES]; static volatile int wake_near = 60;      /* millionths of a second; 0: off */
static inline uint64_t wake_clock(void) { uint64_t t; __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(t)); return t; }
void wake_want(int us) { wake_near = us; }
static long wake_syscall(long nr, long a, long b, long c, long d, long e, long f) {
    if (nr != SYS_futex || b != FUTEX_WAIT_PRIVATE && b != FUTEX_WAKE_PRIVATE) return syscall(nr, a, b, c, d, e, f);
    volatile int *n = &wake_at[((uint64_t)a >> 2 ^ (uint64_t)a >> 14) % WAKE_PLACES].asleep; volatile uint32_t *p = (volatile uint32_t *)a;
    if (b == FUTEX_WAKE_PRIVATE) { __atomic_thread_fence(__ATOMIC_SEQ_CST); return __atomic_load_n(n, __ATOMIC_SEQ_CST) ? syscall(nr, a, b, c, d, e, f) : 0; }
    int us = wake_near; if (us && (!d || ((const struct timespec *)d)->tv_sec || ((const struct timespec *)d)->tv_nsec > us * 1000)) {
        static uint64_t hz; if (!hz) { uint64_t h; __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(h)); hz = h; }
        uint64_t until = wake_clock() + hz * us / 1000000; do { uint32_t v; __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(v) : "r"(p) : "memory"); if (v != (uint32_t)c) { __asm__ volatile("clrex"); errno = EAGAIN; return -1; } __asm__ volatile("wfe" ::: "memory"); } while (wake_clock() < until);
        __asm__ volatile("clrex"); }
    __atomic_add_fetch(n, 1, __ATOMIC_SEQ_CST); long r = syscall(nr, a, b, c, d, e, f); int er = errno; __atomic_sub_fetch(n, 1, __ATOMIC_SEQ_CST); errno = er; return r;
}
