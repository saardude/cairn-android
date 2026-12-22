/* Windows events, semaphores, waiting on handles, and completion routines. The game code itself does without them; its sound library
 * does not. A wait on one object sleeps on that object, a wait on several sleeps on a counter that every signal then raises. */
#include <errno.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include "shims.h"
typedef struct { obj h; volatile u32 count; u32 max; int manual; } waitable;
struct apc { struct apc *next; u64 fn, a, b, d; };
enum { WAIT_IO = 0xc0, WAIT_TIME = 258 };
static volatile u32 signals, several;

static int64_t now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000ll + t.tv_nsec / 1000000; }
void apc_queue(u64 fn, u64 a, u64 b, u64 d) {
    struct apc *n = malloc(sizeof *n), **p = &me->apcs; *n = (struct apc){ 0, fn, a, b, d }; while (*p) p = &(*p)->next; *p = n;
}
static int apc_run(void) {                                      /* queued by this thread only, so no lock */
    int ran = 0; for (struct apc *n; (n = me->apcs); ran = 1) { me->apcs = n->next; call_guest(n->fn, n->a, n->b, n->d, 0); free(n); }
    return ran;
}
static void signalled(waitable *w, int all) {
    futex_wake(&w->count, all ? 1 << 30 : 1);
    if (__atomic_load_n(&several, __ATOMIC_SEQ_CST)) { __atomic_fetch_add(&signals, 1, __ATOMIC_SEQ_CST); futex_wake(&signals, 1 << 30); }
}
void event_set(void *h) { waitable *w = h; __atomic_store_n(&w->count, 1, __ATOMIC_SEQ_CST); signalled(w, w->manual); }
static waitable *make(int type, u32 count, u32 max, int manual) { waitable *w = calloc(1, sizeof *w); w->h.type = type; w->h.refs = 1; w->count = count; w->max = max; w->manual = manual; return w; }
static waitable *of(u64 h, int type) { waitable *w = (waitable *)h; return h && h < (u64)-16 && w->h.type == type ? w : 0; }
static int take(u64 h) {                                        /* 1: it was signalled, and an automatic one is reset; -1: not something to wait for */
    if (!h || h >= (u64)-16) return -1; obj *o = (obj *)h;
    if (o->type == H_THREAD) return __atomic_load_n(&((thr *)o)->done, __ATOMIC_SEQ_CST) != 0;
    if (o->type != H_EVENT && o->type != H_SEM) return -1;
    waitable *w = (waitable *)o; u32 v = __atomic_load_n(&w->count, __ATOMIC_SEQ_CST);
    while (v) if (w->manual || __atomic_compare_exchange_n(&w->count, &v, v - 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return 1;
    return 0;
}
static void wait_for(cpu *c, u32 n, const u64 *h, int all, u32 ms, int alertable) {
    int64_t end = ms == ~0u ? -1 : now_ms() + ms; u32 result = WAIT_TIME;
    if (all && n > 1) { fprintf(stderr, "waiting for all of several handles is not written\n"); set_error(87); RET(~0u); }
    if (n > 1) __atomic_fetch_add(&several, 1, __ATOMIC_SEQ_CST);
    for (;;) {
        if (alertable && apc_run()) { result = WAIT_IO; break; }
        u32 seen = __atomic_load_n(&signals, __ATOMIC_SEQ_CST); int bad = 0, thread = 0, hit = -1;
        for (u32 i = 0; i < n && hit < 0; i++) { int t = take(h[i]); if (t > 0) hit = i; if (t < 0) bad = 1; else if (((obj *)h[i])->type == H_THREAD) thread = 1; }
        if (hit >= 0) { result = hit; break; }
        if (bad) { set_error(6); result = ~0u; break; }
        int64_t left = end < 0 ? -1 : end - now_ms(); if (end >= 0 && left <= 0) break;
        if (n > 1) futex_wait(&signals, seen, thread && (left < 0 || left > 10) ? 10 : left);          /* a thread that ends raises no signal */
        else if (thread) futex_wait(&((thr *)h[0])->done, 0, left);
        else futex_wait(&((waitable *)h[0])->count, 0, left);
    }
    if (n > 1) __atomic_fetch_sub(&several, 1, __ATOMIC_SEQ_CST);
    if (result == WAIT_TIME) set_error(WAIT_TIME); RET(result);
}
W(CreateEventW) { set_error(0); RET(make(H_EVENT, A32(2) != 0, 1, A32(1) != 0)); }
W(SetEvent) { waitable *w = of(A(0), H_EVENT); if (!w) FAIL(6, 0); event_set(w); RET(1); }
W(ResetEvent) { waitable *w = of(A(0), H_EVENT); if (!w) FAIL(6, 0); __atomic_store_n(&w->count, 0, __ATOMIC_SEQ_CST); RET(1); }
W(CreateSemaphoreW) { if ((int)A32(2) <= 0 || A32(1) > A32(2)) FAIL(87, 0); set_error(0); RET(make(H_SEM, A32(1), A32(2), 0)); }
W(ReleaseSemaphore) {
    waitable *w = of(A(0), H_SEM); u32 n = A32(1); if (!w || !n) FAIL(w ? 87 : 6, 0); u32 v = __atomic_load_n(&w->count, __ATOMIC_SEQ_CST);
    do if (v + n > w->max) FAIL(298, 0); while (!__atomic_compare_exchange_n(&w->count, &v, v + n, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    if (P(2)) *(u32 *)P(2) = v; signalled(w, n > 1); RET(1);
}
W(WaitForSingleObject) { u64 h = A(0); wait_for(c, 1, &h, 0, A32(1), 0); }
W(WaitForSingleObjectEx) { u64 h = A(0); wait_for(c, 1, &h, 0, A32(1), A32(2) != 0); }
W(WaitForMultipleObjects) { wait_for(c, A32(0), P(1), A32(2) != 0, A32(3), 0); }
W(WaitForMultipleObjectsEx) { wait_for(c, A32(0), P(1), A32(2) != 0, A32(3), A32(4) != 0); }
W(SleepEx) {
    u32 ms = A32(0); if (A32(1) && apc_run()) RET(WAIT_IO); if (!ms) { sched_yield(); RET(0); }
    if (ms == ~0u) for (;;) pause();
    struct timespec t = { ms / 1000, ms % 1000 * 1000000l }; while (nanosleep(&t, &t) && errno == EINTR); RET(0);
}
