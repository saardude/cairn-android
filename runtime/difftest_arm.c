/* Replays on ARM64 what the original code did on the PC. usage: difftest_arm <image.bin> <recording>...  */
#include <setjmp.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>
#include "difftest_gen.h"
#include "tso_fixup.h"
typedef struct { uint32_t rva; void (*fn)(cpu *restrict); } entry;
extern const entry tests[]; extern const unsigned ntests;
uint8_t *IMG;
static sigjmp_buf back; static volatile int active;
static void on_signal(int s, siginfo_t *i, void *u) {
    if (s == SIGBUS && i->si_code == BUS_ADRALN && tso_fixup(u)) return;
    if (active) { active = 0; siglongjmp(back, s == SIGALRM ? 2 : 1); }
    if (s == SIGALRM) return;
    fprintf(stderr, "harness crashed, signal %d\n", s); _exit(9);
}
void rt_trap(cpu *c, uint32_t rva, const char *why) { __builtin_trap(); }
void rt_dispatch(cpu *c, uint64_t t) { __builtin_trap(); }
void rt_cpuid(cpu *c) { __builtin_trap(); }
static void *fixed(uint64_t a, size_t n, int prot) { void *p = mmap((void *)a, n, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0); return p == (void *)a ? p : 0; }
static void timer(int ms) { struct itimerval t = { .it_value = { ms / 1000, ms % 1000 * 1000 } }; setitimer(ITIMER_REAL, &t, 0); }
static cpu b;
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); struct { uint64_t base; uint32_t size, nrel; } h;
    if (!f || fread(&h, 16, 1, f) != 1) return 2;
    uint32_t *rel = malloc(h.nrel * 4ull);
    IMG = fixed(FIX_IMG, h.size, PROT_READ | PROT_WRITE);
    if (!IMG || fread(rel, 4, h.nrel, f) != h.nrel || fread(IMG, 1, h.size, f) != h.size) return fprintf(stderr, "cannot map the image\n"), 2;
    for (uint32_t i = 0; i < h.nrel; i++) *(uint64_t *)(IMG + rel[i]) += (uint64_t)IMG - h.base;
    mprotect(IMG, h.size, PROT_READ);
    uint8_t *zone = fixed(FIX_ZONE, (8ull << 30) + ARENA, PROT_NONE); if (!zone) return fprintf(stderr, "cannot reserve the arena\n"), 2;
    arena = zone + (4ull << 30); mprotect(arena, ARENA, PROT_READ | PROT_WRITE);
    static uint8_t altstack[65536]; stack_t ss = { .ss_sp = altstack, .ss_size = sizeof altstack }; sigaltstack(&ss, 0);
    struct sigaction sa = { .sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK }; int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGALRM };
    for (int i = 0; i < 6; i++) sigaction(sigs[i], &sa, 0);
    static uint8_t init[ARENA], want[ARENA]; static rec_diff d[ARENA / 8]; rec x; cpu c0;
    unsigned long ran = 0, both = 0, slow = 0, bad = 0;
    FILE *rf = fopen(argv[2], "rb"); if (!rf) return 2;
    unsigned t = 0; int good = 0, wrong = 0; uint32_t now = 0;
    for (;;) {
        int more = fread(&x, sizeof x, 1, rf) == 1 && fread(d, sizeof *d, x.ndiff, rf) == x.ndiff;
        if (now && (!more || x.rva != now)) { printf("FN %s %x\n", wrong ? "bad" : good ? "ok" : "fault", now); good = wrong = 0; }
        if (!more) break;
        now = x.rva; while (t < ntests && tests[t].rva != now) t++;
        if (t == ntests) return fprintf(stderr, "recording does not match\n"), 2;
        if (wrong) continue;
        make_input(x.rva, x.trial, init, &c0); memcpy(arena, init, ARENA);
        b = c0; b.r[4] -= 8; *(uint64_t *)b.r[4] = x.ret;
        int fb = sigsetjmp(back, 1);
        if (!fb) { timer(1000); active = 1; tests[t].fn(&b); active = 0; }
        timer(0); ran++;
        if (x.fault == 2 || fb == 2) { slow++; continue; }
        if (x.fault && fb) { both++; continue; }
        const char *what = 0; int where = 0;
        if (!x.fault != !fb) what = x.fault ? "only original faulted" : "only translation faulted";
        for (int i = 0; !what && i < 16; i++) if (0xf0e9 >> i & 1 && x.r[i] != b.r[i] && !nan2(x.r[i], b.r[i])) what = "register", where = i;
        for (int i = 0; !what && i < 32; i++) if ((i < 2 || i >= 12) && x.v[i / 2].q[i & 1] != b.v[i / 2].q[i & 1] && !nan2(x.v[i / 2].q[i & 1], b.v[i / 2].q[i & 1])) what = "xmm", where = i / 2;
        if (!what) {
            memcpy(want, init, ARENA); for (uint32_t i = 0; i < x.ndiff; i++) ((uint64_t *)want)[d[i].at] = d[i].v;
            for (int i = 0; !what && i < ARENA / 8; i++) { uint64_t p = ((uint64_t *)want)[i], q = ((uint64_t *)arena)[i]; if (p != q && !nan2(p, q)) what = i < DATA / 8 ? "memory" : "stack", where = i * 8; }
        }
        if (what) { wrong++; bad++; printf("MISMATCH f_%x trial %u: %s %d", x.rva, x.trial, what, where);
            if (*what == 'x') printf(" original %016llx %016llx here %016llx %016llx", (long long)x.v[where].q[0], (long long)x.v[where].q[1], (long long)b.v[where].q[0], (long long)b.v[where].q[1]);
            if (*what == 'r') printf(" original %016llx here %016llx", (long long)x.r[where], (long long)b.r[where]);
            puts("");
            if (getenv("DUMP")) {                               /* everything that differs, for one function */
                memcpy(want, init, ARENA); for (uint32_t i = 0; i < x.ndiff; i++) ((uint64_t *)want)[d[i].at] = d[i].v;
                for (int i = 0; i < 16; i++) printf("  r%d start %llx original %llx here %llx%s\n", i, (long long)c0.r[i], (long long)x.r[i], (long long)b.r[i], x.r[i] == b.r[i] ? "" : "  <--");
                for (int i = 0, n = 0; i < ARENA / 8 && n < 40; i++) { uint64_t p = ((uint64_t *)want)[i], q = ((uint64_t *)arena)[i], o = ((uint64_t *)init)[i]; if (p != q) n++, printf("  mem %x (%llx) start %llx original %llx here %llx\n", i * 8, (long long)(arena + i * 8), (long long)o, (long long)p, (long long)q); }
            } } else good++;
    }
    printf("DONE %lu %lu %lu fixups %lu\n", ran, both, slow, tso_fixups);
    return 0;
}
