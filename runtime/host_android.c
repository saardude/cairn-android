/* Runs a translated GameAssembly.dll on ARM64 Android. Command line test host for now:
 * host_arm <image.bin> <game folder on the device> <il2cpp_data folder> [fmod=<rva> powf=<rva>] */
#include <errno.h>
#include <linux/futex.h>
#include <malloc.h>
#include <pthread.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "host_android.h"
#include "tso_fixup.h"
#include "untrap.h"
#include "bridge.h"
#include <setjmp.h>

#if RT_IMG_SYMS
#define IMG_MAX 0x8000000
__asm__(".pushsection .bss.guest_img,\"aw\",%nobits\n.p2align 16\n.globl guest_img\n.hidden guest_img\nguest_img:\n"
    ".irp h,0,1,2,3,4,5,6,7\n.irp l,0,1,2,3,4,5,6,7,8,9,a,b,c,d,e,f\n.globl guest_img_\\h\\l\n.hidden guest_img_\\h\\l\nguest_img_\\h\\l:\n.zero 0x100000\n.endr\n.endr\n.popsection\n");
#else
uint8_t *IMG;
#endif
uint32_t img_size; char game_dir[512]; int verbose;
thr *volatile threads[512];
_Thread_local thr *me;
static volatile int process_attached;
enum { GUEST_STACK = 4 << 20, HOST_STACK = 64 << 20, SIG_STOP_THREAD = SIGURG };
#ifdef RT_TRACE
_Thread_local uint32_t rt_ring[256]; _Thread_local uint8_t rt_ringpos;
#endif

/* ---------------------------------------------------------------- failure reports */
static const char *export_at(uint32_t rva) { for (const guest_export *e = guest_exports; e->name; e++) if (e->rva == rva) return e->name; return ""; }
uint64_t engine_base, engine_lo, engine_hi;
static void engine_trace(uint64_t sp) {                         /* return addresses into Unity's code on the host stack; tools/recomp/engine_names.py names them */
    if (!engine_lo || !me) return; fprintf(stderr, "engine calls:");
    for (int n = 0; sp + 8 <= me->host_hi && n < 24; sp += 8) {
        uint64_t v = *(uint64_t *)sp; if (v <= engine_lo || v >= engine_hi || v & 3) continue;
        uint32_t op = *(uint32_t *)(v - 4); if (op >> 26 == 0x25 || (op & 0xfffffc1f) == 0xd63f0000) { fprintf(stderr, " unity+%llx", (unsigned long long)(v - engine_base)); n++; }
    }
    fprintf(stderr, "\n");
}
static uint64_t fault_sp;
_Noreturn void die(cpu *c, const char *what, uint64_t a) {
    fflush(stdout); fprintf(stderr, "STOP: %s %llx (thread %d)\n", what, (unsigned long long)a, gettid());
#ifdef RT_TRACE
    fprintf(stderr, "last functions entered, newest first:");
    for (int i = 1; i <= 24; i++) { uint32_t r = rt_ring[(uint8_t)(rt_ringpos - i)]; fprintf(stderr, " %x%s%s", r, *export_at(r) ? "=" : "", export_at(r)); }
    fprintf(stderr, "\n");
#endif
    if (c && me) {
        fprintf(stderr, "guest return addresses on the stack:");
        for (uint64_t p = c->r[4] & ~7ull, n = 0; p >= (uint64_t)me->lo && p < me->hi && p < c->r[4] + 3200 && n < 20; p += 8) {
            uint64_t v = *(uint64_t *)p - (uint64_t)IMG;
            if (v > 0x1000 && v < 0x5600000) { fprintf(stderr, " %llx", (unsigned long long)v); n++; }
        }
        fprintf(stderr, "\n");
    }
    engine_trace(fault_sp ? fault_sp : (uint64_t)__builtin_frame_address(0)); fflush(stderr); _exit(3);
}
void rt_missing(cpu *c, uint32_t rva) { die(c, "call to a function outside the translated sections", rva); }
void rt_trap(cpu *c, uint32_t rva, const char *why) { fprintf(stderr, "trap: %s\n", why); die(c, "trap at", rva); }
void rt_unhandled(cpu *c, guest_exc *r, const char *why) {
    fprintf(stderr, "unhandled exception %x: %s", r->code, why);
    if (r->code == 0xE06D7363 && r->nparams >= 4 && r->info[2]) {
        uint8_t *b = (uint8_t *)r->info[3]; uint32_t *ti = (uint32_t *)r->info[2], *cta = (uint32_t *)(b + ti[3]), *ct = (uint32_t *)(b + cta[1]);
        fprintf(stderr, ", type %s", (char *)(b + ct[1]) + 16);
    }
    fprintf(stderr, "\n"); die(c, "exception", r->code);
}
/* An Intel processor with SSE up to 4.1 and nothing newer: what the translator covers */
void rt_cpuid(cpu *c) {
    uint32_t leaf = (uint32_t)c->r[0], sub = (uint32_t)c->r[1], a = 0, b = 0, x = 0, d = 0;
    if (leaf == 0) a = 7, b = 0x756e6547, d = 0x49656e69, x = 0x6c65746e;
    if (leaf == 1) a = 0x906ed, b = 0x00080800, x = 1 | 1 << 9 | 1 << 13 | 1 << 19 | 1 << 23, d = 1 | 1 << 4 | 1 << 8 | 1 << 15 | 1 << 19 | 1 << 23 | 1 << 24 | 1 << 25 | 1 << 26;
    /* leaf 7 stays empty: with "fast rep movsb" (b, bit 9) the C runtime copies everything above 2 KB with that instruction, which is one ordered
     * store per byte here. Without it the same function copies 16 bytes at a time. */
    if (leaf == 0x80000000) a = 0x80000001;
    if (leaf == 0x80000001) x = 1, d = 1 << 11 | 1 << 20 | 1 << 29;
    c->r[0] = a; c->r[3] = b; c->r[1] = x; c->r[2] = d;
}

/* ---------------------------------------------------------------- waiting */
int futex_wait_r(volatile void *p, uint32_t v, int64_t ms) {
    struct timespec t = { ms / 1000, ms % 1000 * 1000000 };
    return !(syscall(SYS_futex, p, FUTEX_WAIT_PRIVATE, v, ms < 0 ? 0 : &t, 0, 0) == -1 && errno == ETIMEDOUT);
}
void futex_wait(volatile void *p, uint32_t v, int64_t ms) { futex_wait_r(p, v, ms); }
void futex_wake(volatile void *p, int n) { syscall(SYS_futex, p, FUTEX_WAKE_PRIVATE, n, 0, 0, 0); }

/* ---------------------------------------------------------------- threads
 * Guest values live on the guest stack and wherever the C compiler put them: on the host stack or in ARM registers. The collector
 * knows the guest stack. push_host_stacks() gives it the host stacks as well; the signal frame of a stopped thread, which holds
 * every ARM register, is at the bottom of its range. On threads started here the guest stack is part of the host stack. */
uint32_t gc_push_stack_rva = 0x68aab0, gc_push_all_return_rva = 0x69058d;       /* GC_push_all_stack(low, high), and where GC_push_all_stacks() asks for its thread */
enum { RSP_MARGIN = 256 << 10 };                                /* the running function keeps rsp in a C local; c->r[4] is from the latest call */
static uint64_t guest_sp(thr *t) { uint64_t s = (t->c->r[4] & ~15ull) - RSP_MARGIN; return s < t->glo ? t->glo : s; }
__attribute__((noinline)) void push_host_stacks(void) {
    jmp_buf here; setjmp(here); me->host_sp = (uint64_t)&here & ~15ull;
    for (int i = 0; i < 512; i++) { thr *t = threads[i];
        if (t && (t == me || __atomic_load_n(&t->stopped, __ATOMIC_SEQ_CST)) && t->host_sp < t->host_hi) call_guest((uint64_t)IMG + gc_push_stack_rva, t->host_sp, t->host_hi, 0, 0); }
}
static void on_stop(int s, siginfo_t *i, void *u) {
    thr *t = me; if (!t) return;
    int e = errno; volatile uint64_t here = 0;
    t->host_sp = (uint64_t)&here & ~15ull; t->sp = guest_sp(t);
    __atomic_store_n(&t->stopped, 1, __ATOMIC_SEQ_CST); futex_wake(&t->stopped, 1);
    for (int n; (n = __atomic_load_n(&t->suspend, __ATOMIC_SEQ_CST)) > 0;) futex_wait(&t->suspend, n, -1);
    __atomic_store_n(&t->stopped, 0, __ATOMIC_SEQ_CST); futex_wake(&t->stopped, 1);
    errno = e;
}
#ifdef RT_TRACE
static unsigned fix_count[4096]; static uint32_t fix_who[4096];     /* which functions make unaligned accesses */
#endif
/* PERF=1: every 5 seconds, how often the slow paths were taken and from where */
static int perf; static unsigned long n_redirect, n_native; typedef struct { uint64_t key; unsigned n; } spot; static spot redirects[4096], fixups[4096];
static void count(spot *t, uint64_t key) { spot *s = &t[key * 0x9e3779b97f4a7c15ull >> 52]; s->key = key; __atomic_fetch_add(&s->n, 1, __ATOMIC_RELAXED); }
static void top(const char *what, spot *t, uint64_t base) {
    fprintf(stderr, "    %s:", what);
    for (int k = 0; k < 8; k++) { int b = 0; for (int i = 1; i < 4096; i++) if (t[i].n > t[b].n) b = i; if (!t[b].n) break; fprintf(stderr, " %u at %llx", t[b].n, (unsigned long long)(t[b].key - base)); t[b].n = 0; }
    fprintf(stderr, "\n"); for (int i = 0; i < 4096; i++) t[i].n = 0;
}
unsigned long host_fixups(void) { return tso_fixups; }
static void *perf_thread(void *x) {
    for (unsigned long r = 0, f = 0, n = 0;; r = n_redirect, f = tso_fixups, n = n_native) {
        sleep(5); fprintf(stderr, "perf, per second: %lu engine calls by signal, %lu unaligned accesses, %lu calls to the engine\n", (n_redirect - r) / 5, (tso_fixups - f) / 5, (n_native - n) / 5);
        if (getenv("PERF")[0] == '2') for (int i = 0; i < 4096; i++) if (fixups[i].n >= 50) fprintf(stderr, "UN %lld %u\n", (long long)(fixups[i].key - (uint64_t)rt_dispatch), fixups[i].n);     /* for unaligned.py */
        top("engine calls, game function", redirects, (uint64_t)IMG); top("unaligned, library address", fixups, (uint64_t)rt_dispatch);
    }
    return x;
}
void perf_start(void) { pthread_t t; if (getenv("PERF")) { perf = 1; fprintf(stderr, "perf: rt_dispatch at %p\n", rt_dispatch); pthread_create(&t, 0, perf_thread, 0); } }
static void on_fault(int s, siginfo_t *i, void *u) {
    if (perf && s == SIGBUS && i->si_code == BUS_ADRALN) count(fixups, ((ucontext_t *)u)->uc_mcontext.pc);
    uint64_t from = ((ucontext_t *)u)->uc_mcontext.pc;
    if (s == SIGBUS && i->si_code == BUS_ADRALN && tso_fixup(u)) {
        untrap_count(from);
#ifdef RT_TRACE
        uint32_t f = rt_ring[(uint8_t)(rt_ringpos - 1)]; __atomic_fetch_add(&fix_count[f * 2654435761u >> 20], 1, __ATOMIC_RELAXED); fix_who[f * 2654435761u >> 20] = f;
#endif
        return;
    }
    if (s == SIGBUS && i->si_code == BUS_ADRALN && untrap_done(from)) return;
    ucontext_t *x = u;
    if (s == SIGSEGV && x->uc_mcontext.pc - (uint64_t)IMG < img_size) {     /* the engine called a guest function: not executable, so it lands here */
        if (perf) { __atomic_fetch_add(&n_redirect, 1, __ATOMIC_RELAXED); count(redirects, x->uc_mcontext.pc); }
        x->uc_mcontext.regs[16] = x->uc_mcontext.pc; x->uc_mcontext.pc = (uint64_t)native_from_guest_address; return;
    }
    signal(SIGSEGV, SIG_DFL); signal(SIGBUS, SIG_DFL);
    fprintf(stderr, "fault: signal %d, address %p, host pc host_arm+%llx lr +%llx, image at %p\n", s, i->si_addr,
            (unsigned long long)(x->uc_mcontext.pc - (uint64_t)&guest) , (unsigned long long)(x->uc_mcontext.regs[30] - (uint64_t)&guest), IMG);
    uint64_t at[2] = { x->uc_mcontext.pc, x->uc_mcontext.regs[30] }; for (int k = 0; k < 2; k++) if (at[k] > engine_lo && at[k] < engine_hi) fprintf(stderr, "%s unity+%llx\n", k ? "lr" : "in", (unsigned long long)(at[k] - engine_base));
    fault_sp = x->uc_mcontext.sp; die(me ? me->c : 0, "crash", (uint64_t)i->si_addr);
}
/* Report what every thread is doing, for finding hangs: STALL_AFTER=<seconds> in the environment */
static volatile int reported;
static void on_report(int s, siginfo_t *i, void *u) {
    thr *t = me; ucontext_t *x = u; char b[2400]; int n = 0;
#define P_(...) n += snprintf(b + n, n < 2300 ? sizeof b - n : 0, __VA_ARGS__)
    P_("  thread %d: suspend %d stopped %d hold %d, pc %llx (host_arm+%llx) lr host_arm+%llx x0 %llx x1 %llx x2 %llx x8 %llx\n", gettid(), t ? t->suspend : -1, t ? t->stopped : -1, t ? t->hold : -1,
       (unsigned long long)x->uc_mcontext.pc, (unsigned long long)(x->uc_mcontext.pc - (uint64_t)&guest), (unsigned long long)(x->uc_mcontext.regs[30] - (uint64_t)&guest),
       (unsigned long long)x->uc_mcontext.regs[0], (unsigned long long)x->uc_mcontext.regs[1], (unsigned long long)x->uc_mcontext.regs[2], (unsigned long long)x->uc_mcontext.regs[8]);
#ifdef RT_TRACE
    P_("    entered, newest first:"); for (int k = 1; k <= 24; k++) P_(" %x", rt_ring[(uint8_t)(rt_ringpos - k)]); P_("\n");
#endif
    write(2, b, n); __atomic_fetch_add(&reported, 1, __ATOMIC_SEQ_CST);
}
static void report_all(void) {
    for (int i = 0, want = 0; i < 512; i++) {
        thr *t = threads[i]; if (!t) continue;
        want = reported + 1; syscall(SYS_tgkill, getpid(), t->tid, SIGUSR2);
        int k = 0; while (reported < want && k++ < 200) usleep(1000);
        if (k >= 200) fprintf(stderr, "  thread %d did not answer\n", t->tid);
    }
}
static const guest_module *modules[7]; static int nmodules;     /* the DLLs besides the game code that were found and loaded */
static uint8_t *tls_block(const guest_info *g) { uint8_t *b = calloc(1, g->tls_size + 64); if (g->tls_size) memcpy(b, IMG + g->tls_data, g->tls_size); return b; }
static uint32_t dll_main(const guest_info *g, uint32_t shift, uint32_t reason) {
    uint64_t at = (uint64_t)IMG + shift;
    if (g->tls_callbacks) for (uint64_t *cb = (uint64_t *)(IMG + g->tls_callbacks); *cb; cb++) call_guest(*cb, at, reason, 0, 0);
    return (uint32_t)call_guest((uint64_t)IMG + g->entry, at, reason, 0, 0);
}
static uint32_t start_modules(void) {                           /* returns what the game code's DllMain says */
    uint32_t ok = dll_main(&guest, 0, 1);
    for (int m = 0; m < nmodules; m++) { uint32_t k = dll_main(&modules[m]->info, modules[m]->shift, 1); fprintf(stderr, "%s: %u functions, DllMain returned %u\n", modules[m]->dll, modules[m]->nfns, k); }
    process_attached = 1; return ok;
}
uint64_t module_open(const char *dll) { for (int m = 0; m < nmodules; m++) if (!strcasecmp(dll, modules[m]->dll)) return (uint64_t)IMG + modules[m]->shift; return 0; }
uint64_t module_find(uint64_t handle, const char *name) {       /* 0: not one of these DLLs, or no such export */
    for (int m = 0; m < nmodules; m++) if (handle == (uint64_t)IMG + modules[m]->shift) for (const guest_export *e = modules[m]->exports; e->name; e++) if (!strcmp(e->name, name)) return (uint64_t)IMG + e->rva;
    return 0;
}
#define OWNER(c) (*(thr **)((c) + 1))                           /* the same as <me>, right behind the registers: a thread variable costs a call in a library */
static void setup(thr *t, cpu *c, uint8_t *stack) {
    memset(c, 0, sizeof *c); OWNER(c) = t;
    uint64_t *teb = calloc(1, 0x2000), *slots = calloc(64, 8);
    slots[0] = (uint64_t)tls_block(&guest);                     /* the game's TLS index is 0, the other DLLs follow */
    for (int m = 0; m < nmodules; m++) slots[m + 1] = (uint64_t)tls_block(&modules[m]->info);
    teb[1] = (uint64_t)stack + GUEST_STACK; teb[2] = (uint64_t)stack; teb[6] = (uint64_t)teb; teb[0x58 / 8] = (uint64_t)slots;
    teb[0x40 / 8] = getpid(); teb[0x48 / 8] = gettid();
    c->gs_base = (uint64_t)teb; c->r[4] = (uint64_t)stack + GUEST_STACK - 4096;
    t->c = c; t->tid = gettid(); t->glo = (uint64_t)stack; t->hi = t->glo + GUEST_STACK; me = t;
    for (int i = 0; i < 512; i++) { thr *none = 0; if (__atomic_compare_exchange_n(&threads[i], &none, t, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break; }
}
static void announce(uint32_t reason) {
    if (!process_attached) return;
    dll_main(&guest, 0, reason); for (int m = 0; m < nmodules; m++) dll_main(&modules[m]->info, modules[m]->shift, reason);
}
static pthread_key_t leave_key;
static void leave(void *x) {                                    /* a thread made by somebody else ends */
    thr *t = x; if (me != t) return; if (process_attached) { announce(3); fls_thread_exit(t); }
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIG_STOP_THREAD); pthread_sigmask(SIG_BLOCK, &s, 0);
    for (int i = 0; i < 512; i++) { thr *mine = t; if (__atomic_compare_exchange_n(&threads[i], &mine, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break; }
    me = 0; uint64_t stack = t->glo; __atomic_store_n(&t->done, 1, __ATOMIC_SEQ_CST); futex_wake(&t->done, 100);
    if (!__atomic_sub_fetch(&t->h.refs, 1, __ATOMIC_SEQ_CST)) free(t);
    munmap((void *)stack, GUEST_STACK);
}
static void make_leave_key(void) { pthread_key_create(&leave_key, leave); }
cpu *rt_current(void) {                                         /* also called on threads that somebody else made */
    if (me) return me->c;
    thr *t = calloc(1, sizeof *t); t->h.type = H_THREAD; t->h.refs = 1; t->foreign = 1;
    pthread_attr_t a; void *lo; size_t n; pthread_getattr_np(pthread_self(), &a); pthread_attr_getstack(&a, &lo, &n); pthread_attr_destroy(&a); t->host_hi = (uint64_t)lo + n;
    static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, make_leave_key); pthread_setspecific(leave_key, t);
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIG_STOP_THREAD); sigaddset(&s, SIGBUS); pthread_sigmask(SIG_UNBLOCK, &s, 0);
    uint8_t *stack = mmap(0, GUEST_STACK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); t->lo = (uint64_t)stack;
    setup(t, aligned_alloc(64, sizeof(cpu) + 64 + 63 & ~63ull), stack); announce(2);
    return t->c;
}
typedef struct { thr *t; uint64_t (*host)(void *); void *arg; } launch;
static __attribute__((noinline)) void run_on_own_stack(launch *l) {
    struct { _Alignas(64) uint8_t stack[GUEST_STACK]; cpu c; thr *owner[2]; } area; thr *t = l->t;
    __asm__ volatile("" : : "r"(&area) : "memory");
    pthread_attr_t a; void *lo; size_t n; pthread_getattr_np(pthread_self(), &a); pthread_attr_getstack(&a, &lo, &n); pthread_attr_destroy(&a);
    t->lo = (uint64_t)lo + 65536;
    t->host_hi = (uint64_t)area.stack;
    setup(t, &area.c, area.stack);
    __atomic_store_n(&t->started, 1, __ATOMIC_SEQ_CST); futex_wake(&t->started, 100);
    while (__atomic_load_n(&t->hold, __ATOMIC_SEQ_CST)) futex_wait(&t->hold, 1, -1);
    announce(2);
    t->exit_code = (uint32_t)(l->host ? l->host(l->arg) : call_guest(t->fn, t->arg, 0, 0, 0));
    announce(3); fls_thread_exit(t);
}
static void *thread_main(void *x) {
    launch l = *(launch *)x; free(x); thr *t = l.t;
    run_on_own_stack(&l);
    sigset_t s; sigemptyset(&s); sigaddset(&s, SIG_STOP_THREAD); pthread_sigmask(SIG_BLOCK, &s, 0);      /* its stack is going away */
    for (int i = 0; i < 512; i++) { thr *mine = t; if (__atomic_compare_exchange_n(&threads[i], &mine, 0, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break; }
    me = 0; __atomic_store_n(&t->done, 1, __ATOMIC_SEQ_CST); futex_wake(&t->done, 100);
    if (!__atomic_sub_fetch(&t->h.refs, 1, __ATOMIC_SEQ_CST)) free(t);
    return 0;
}
thr *start_thread(uint64_t (*host)(void *), void *hostarg, uint64_t fn, uint64_t arg, int hold) {
    thr *t = calloc(1, sizeof *t); t->h.type = H_THREAD; t->h.refs = 2; t->fn = fn; t->arg = arg; t->hold = hold;   /* itself and the caller */
    launch *l = malloc(sizeof *l); *l = (launch){ t, host, hostarg };
    pthread_attr_t a; pthread_t p; pthread_attr_init(&a); pthread_attr_setstacksize(&a, HOST_STACK); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int e = pthread_create(&p, &a, thread_main, l); pthread_attr_destroy(&a);
    if (e) { free(l); free(t); return 0; }
    while (!__atomic_load_n(&t->started, __ATOMIC_SEQ_CST)) futex_wait(&t->started, 0, -1);
    return t;
}
void host_run_threads(uint64_t (*fn)(void *), int n) {
    thr *t[16];
    for (int i = 0; i < n; i++) t[i] = start_thread(fn, (void *)(intptr_t)i, 0, 0, 0);
    for (int i = 0; i < n; i++) { while (!__atomic_load_n(&t[i]->done, __ATOMIC_SEQ_CST)) futex_wait(&t[i]->done, 0, -1); if (!__atomic_sub_fetch(&t[i]->h.refs, 1, __ATOMIC_SEQ_CST)) free(t[i]); }
}

/* ---------------------------------------------------------------- calls */
static int32_t *fn_at;                                          /* distance from rt_dispatch to the function at each multiple of 16, or 0 */
static uint32_t *page_first;                                    /* index of the first function at or after each 4 KB page */
static void index_functions(void) {
    uint32_t pages = (img_size >> 12) + 2, k = 0; page_first = malloc(pages * 4);
    for (uint32_t p = 0; p < pages; p++) { while (k < guest_nfns && guest_fns[k].rva < p << 12) k++; page_first[p] = k; }
    int32_t *t = mmap(0, (img_size >> 4) * 4ull + 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (t == MAP_FAILED) abort();
    for (k = 0; k < guest_nfns; k++) if (!(guest_fns[k].rva & 15)) t[guest_fns[k].rva >> 4] = (int32_t)((int64_t)guest_fns[k].fn - (int64_t)rt_dispatch);
    for (int m = 0; m < nmodules; m++) for (k = 0; k < modules[m]->nfns; k++) if (!(modules[m]->fns[k].rva & 15)) t[modules[m]->fns[k].rva >> 4] = (int32_t)((int64_t)modules[m]->fns[k].fn - (int64_t)rt_dispatch);
    fn_at = t;
}
void (*host_replace(uint32_t rva, void (*fn)(cpu *)))(cpu *) {  /* everyone who calls the function through a pointer gets <fn> from now on; returns the game's version */
    if (!fn_at || rva >= img_size || rva & 15 || !fn_at[rva >> 4]) return 0; int32_t was = fn_at[rva >> 4]; __atomic_store_n(&fn_at[rva >> 4], (int32_t)((int64_t)fn - (int64_t)rt_dispatch), __ATOMIC_RELEASE); return (void (*)(cpu *))((int64_t)rt_dispatch + was);
}
static __attribute__((noinline)) void dispatch_rest(cpu *c, uint64_t target);
void rt_dispatch(cpu *c, uint64_t target) {                     /* nearly always a jump straight to the function, with nothing saved on the way */
    uint64_t rva = target - (uint64_t)IMG;
    if (__builtin_expect(rva < img_size && !(rva & 15), 1)) { int32_t d = fn_at[rva >> 4]; if (__builtin_expect(d != 0, 1)) { ((void (*)(cpu *))((int64_t)rt_dispatch + d))(c); return; } }
    dispatch_rest(c, target);
}
static void dispatch_rest(cpu *c, uint64_t target) {
    uint64_t rva = target - (uint64_t)IMG;
    if (rva < img_size) {
        uint32_t lo = page_first[rva >> 12], hi = page_first[(rva >> 12) + 1];
        while (lo < hi) { uint32_t m = (lo + hi) / 2; if (guest_fns[m].rva < rva) lo = m + 1; else hi = m; }
        if (lo < guest_nfns && guest_fns[lo].rva == rva) { guest_fns[lo].fn(c); return; }
        for (int m = 0; m < nmodules; m++) for (uint32_t k = 0; k < modules[m]->nfns; k++) if (modules[m]->fns[k].rva == rva) { modules[m]->fns[k].fn(c); return; }     /* only the few that are not at a multiple of 16 */
        die(c, "indirect call to an unknown function", rva);
    }
    if (target < 65536) die(c, "call to address", target);
    thr *t = OWNER(c); uint64_t before = t->native_rsp, rsp = t->native_rsp = c->r[4];
    if (target >= SHIM_BASE && target < NATIVE_BASE) { if (target < PLUGIN_BASE) shim_call(c, target); else plugin_call(c, target); } else { if (perf) __atomic_fetch_add(&n_native, 1, __ATOMIC_RELAXED); native_call(c, target); }
    t->native_rsp = before; c->r[4] = rsp + 8;
}
static void enter_guest(cpu *c, uint64_t target, const uint64_t *more) {
    thr *t = OWNER(c); uint64_t rsp = c->r[4], caller = t->native_rsp; struct rt_bridge b, *before = c->bridges;
    c->r[4] = ((rsp - 256) & ~15ull) - 32 - 16 * 8; memset((void *)(c->r[4] + 32), 0, 16 * 8); if (more) memcpy((void *)(c->r[4] + 32), more, 32);
    if (caller) { b.rsp = c->r[4]; b.next = 0; b.prev = before; b.caller_rsp = caller; c->bridges = &b; push64(c, RT_BRIDGE_PC); }      /* exceptions pass through the native code in between */
    else push64(c, 0);
    rt_dispatch(c, target); c->bridges = before; t->native_rsp = caller; c->r[4] = rsp;
}
uint64_t call_guest(uint64_t t, uint64_t a, uint64_t b, uint64_t d, uint64_t e) {
    cpu *c = rt_current(); c->r[1] = a; c->r[2] = b; c->r[8] = d; c->r[9] = e; enter_guest(c, t, 0); return c->r[0];
}
uint64_t call_guest8(uint64_t t, const uint64_t *a) {
    cpu *c = rt_current(); c->r[1] = a[0]; c->r[2] = a[1]; c->r[8] = a[2]; c->r[9] = a[3]; enter_guest(c, t, a + 4); return c->r[0];
}
double call_dd(uint32_t rva, double a, double b, int single) {
    cpu *c = rt_current();
    if (single) { c->v[0].f[0] = (float)a; c->v[1].f[0] = (float)b; } else { c->v[0].d[0] = a; c->v[1].d[0] = b; }
    enter_guest(c, (uint64_t)IMG + rva, 0); return single ? c->v[0].f[0] : c->v[0].d[0];
}

/* ---------------------------------------------------------------- start-up */
__attribute__((weak)) const guest_module *const guest_modules[] = { 0 };       /* replaced by the modules.c of a build with more DLLs */
static int map_dll(const char *file, uint32_t shift, uint32_t room, uint32_t *size) {
    struct { uint64_t base; uint32_t size, nrel; } h; FILE *f = fopen(file, "rb");
    if (!f || fread(&h, 16, 1, f) != 1) { fprintf(stderr, "cannot read %s\n", file); if (f) fclose(f); return 0; }
    uint32_t *rel = malloc(h.nrel * 4ull); int ok = h.size <= room && fread(rel, 4, h.nrel, f) == h.nrel && fread(IMG + shift, 1, h.size, f) == h.size; fclose(f);
    if (!ok) fprintf(stderr, "%s is damaged\n", file);
    else for (uint32_t i = 0; i < h.nrel; i++) *(uint64_t *)(IMG + shift + rel[i]) += (uint64_t)IMG + shift - h.base;
    free(rel); *size = h.size; return ok;
}
static void link_dll(const guest_import *imports, const guest_info *g, uint32_t shift, uint32_t index) {
    for (const guest_import *i = imports; i->dll; i++) *(uint64_t *)(IMG + i->iat) = shim_address(i->dll, i->name, i->ordinal);
    if (g->tls_index) *(uint32_t *)(IMG + g->tls_index) = index;
    rt_unwind_add(shift, g->pdata, g->pdata_size);
}
/* The game code comes from <image>; the other DLLs from files next to it, named after the DLL. One that is missing is left out. */
static int load(const char *image) {
#if !RT_IMG_SYMS
    enum { IMG_MAX = 0x8000000 };
    if ((IMG = mmap(0, IMG_MAX, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0)) == MAP_FAILED) return fprintf(stderr, "no room for the game code\n"), 0;
#endif
    if (!map_dll(image, 0, IMG_MAX, &img_size)) return 0;
    link_dll(guest_imports, &guest, 0, 0); const char *slash = strrchr(image, '/'); int dir = slash ? slash + 1 - image : 0;
    for (const guest_module *const *m = guest_modules; *m && nmodules < 7; m++) {
        char p[1100]; uint32_t size; snprintf(p, sizeof p, "%.*s%s.bin", dir, image, (*m)->dll);
        if ((*m)->shift < img_size || !map_dll(p, (*m)->shift, IMG_MAX - (*m)->shift, &size) || size != (*m)->size) { fprintf(stderr, "%s is left out\n", (*m)->dll); continue; }
        modules[nmodules++] = *m; link_dll((*m)->imports, &(*m)->info, (*m)->shift, nmodules); img_size = (*m)->shift + size;
    }
    index_functions();
    perf_start();
    return 1;
}
static uint64_t ex(const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, name)) return call_guest((uint64_t)IMG + e->rva, a, b, c, d);
    fprintf(stderr, "no export %s\n", name); exit(2);
}
static uint64_t stack_size(void) { pthread_attr_t a; void *lo; size_t n; pthread_getattr_np(pthread_self(), &a); pthread_attr_getstack(&a, &lo, &n); pthread_attr_destroy(&a); return n; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int il2cpp_tests(uint64_t (*call)(const char *, uint64_t, uint64_t, uint64_t, uint64_t), int argc, char **argv);
void crt_hashes(double (*dd)(uint32_t, double, double, int), int argc, char **argv);
static int g_argc; static char **g_argv;
int bridge_tests(uint64_t (*call)(const char *, uint64_t, uint64_t, uint64_t, uint64_t));
static uint64_t guest_main(void *x) {
    double t0 = ms();
    process_attached = 0; uint64_t r = start_modules();
    printf("DllMain returned %u\n", (unsigned)r); fflush(stdout); if (!(uint32_t)r) return 1;
    ex("il2cpp_set_data_dir", (uint64_t)g_argv[3], 0, 0, 0);
    r = ex("il2cpp_init", (uint64_t)"IL2CPP Root Domain", 0, 0, 0);
    printf("il2cpp_init returned %u after %.0f ms\n", (unsigned)r, ms() - t0); fflush(stdout); if (!(uint32_t)r) return 1;
    crt_hashes(call_dd, g_argc - 4, g_argv + 4);
    int bad = bridge_tests(ex); bad += il2cpp_tests(ex, g_argc - 4, g_argv + 4);
    printf("      unaligned accesses fixed up: %lu\n", tso_fixups);
#ifdef RT_TRACE
    for (int k = 0; k < 12; k++) { int b = 0; for (int i = 0; i < 4096; i++) if (fix_count[i] > fix_count[b]) b = i; if (!fix_count[b]) break; printf("        %u in %x\n", fix_count[b], fix_who[b]); fix_count[b] = 0; }
#endif
    fflush(stdout);
    return bad;
}
long il2cpp_test_rounds(void);
static void take_signals(void) {
    struct sigaction f = { .sa_sigaction = on_fault, .sa_flags = SA_SIGINFO | SA_NODEFER | SA_RESTART }, s = { .sa_sigaction = on_stop, .sa_flags = SA_SIGINFO | SA_RESTART }, rp = { .sa_sigaction = on_report, .sa_flags = SA_SIGINFO | SA_RESTART };
    sigaction(SIGSEGV, &f, 0); sigaction(SIGBUS, &f, 0); sigaction(SIGILL, &f, 0); sigaction(SIGTRAP, &f, 0); sigaction(SIG_STOP_THREAD, &s, 0); sigaction(SIGUSR2, &rp, 0);
}
/* For engine_android.c: load the game code and run its DllMain on this thread, which belongs to the engine */
int host_start(const char *image) {
    mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, M_HEAP_TAGGING_LEVEL_NONE); take_signals();
    if (!load(image)) return 0;
    uint32_t ok = start_modules();
    fprintf(stderr, "game code loaded at %p: %u functions, DllMain returned %u, %llu KB of stack left on this thread\n", IMG, guest_nfns, ok, (unsigned long long)((uint64_t)&ok - (me->host_hi - stack_size())) >> 10);
    return ok != 0;
}
static int host_main(int argc, char **argv) {
    if (argc < 4) return fprintf(stderr, "usage: host_arm <image.bin> <game folder> <il2cpp_data folder>\n"), 2;
    mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, M_HEAP_TAGGING_LEVEL_NONE);    /* guest code cannot handle tagged pointers; an app needs allowNativeHeapPointerTagging="false" */
    g_argc = argc; g_argv = argv; verbose = getenv("HOST_VERBOSE") != 0; snprintf(game_dir, sizeof game_dir, "%s", argv[2]);
    take_signals();
    if (!load(argv[1])) return 2;
    printf("mapped %u MB, %u translated functions\n", img_size >> 20, guest_nfns); fflush(stdout);
    thr *t = start_thread(guest_main, 0, 0, 0, 0);
    double limit = ms() + (getenv("STALL_AFTER") ? atof(getenv("STALL_AFTER")) * 1e3 : 100000);
    while (!__atomic_load_n(&t->done, __ATOMIC_SEQ_CST)) { futex_wait(&t->done, 0, 1000); if (ms() > limit) { long r0 = il2cpp_test_rounds(); sleep(2); long r1 = il2cpp_test_rounds(); fprintf(stderr, "STOP: timed out, %s: %ld thread test rounds done, %ld in the last 2 s\n", r1 > r0 ? "still working" : "stuck", r1, r1 - r0); report_all(); _exit(4); } }
    fflush(stdout); return (int)t->exit_code;
}
int main(int argc, char **argv) { _exit(host_main(argc, argv)); }

/* The same tests inside an app (android/runtimetest). The log goes to <data folder>/log.txt. */
#include <jni.h>
JNIEXPORT jint JNICALL Java_org_cairnport_runtimetest_MainActivity_run(JNIEnv *env, jclass cls, jstring folder, jstring environment) {
    static char p[4][600]; const char *d = (*env)->GetStringUTFChars(env, folder, 0), *v = (*env)->GetStringUTFChars(env, environment, 0);
    snprintf(p[0], 600, "%s/image.bin", d); snprintf(p[1], 600, "%s/game", d); snprintf(p[2], 600, "%s/il2cpp_data", d); snprintf(p[3], 600, "%s/log.txt", d);
    char *e = strdup(v); for (char *w = strtok(e, " "); w; w = strtok(0, " ")) putenv(w);
    if (!freopen(p[3], "w", stdout)) return -1;
    dup2(fileno(stdout), 2); setvbuf(stderr, 0, _IONBF, 0);
    char *argv[] = { "app", p[0], p[1], p[2], "fmod=6c0350", "powf=6c27f0", 0 };
    int code = host_main(6, argv); printf("exit %d\n", code); fflush(stdout); return code;
}
