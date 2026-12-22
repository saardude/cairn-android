/* Windows x64 harness for tools/recomp/difftest.py: original machine code versus translated C.
 * usage: difftest <image.bin> <trials> [first test]
 * RECORD=<file> in the environment: only run the originals, at fixed addresses, and save the results for difftest_arm.c.
 * Prints one line per mismatch and a summary. Exit code 0 = no mismatches. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include "difftest_gen.h"

/* ALL_REGS=0: compare rax, xmm0 and the registers a function must preserve; for code from reglocal.py,
 * which leaves dead values and rsp out of the struct */
#ifndef ALL_REGS
#define ALL_REGS 0
#endif
typedef struct { uint32_t rva; void (*fn)(cpu *restrict); } entry;
extern const entry tests[];
extern const unsigned ntests;
uint8_t *IMG;

void run_guarded(cpu *c, void *fn, int native);     /* below; returns even when the code faults */
extern char run_recover[];
uint64_t g_rsp, g_fn, g_rax;
cpu *g_cpu;
static volatile LONG active, faulted;
static volatile LONG64 ticket;
static HANDLE main_thread;
static DWORD fcode; static uint64_t frip, faddr, frsp;

__asm__(
".globl run_guarded\nrun_guarded:\n"
"push %rbx\npush %rbp\npush %rdi\npush %rsi\npush %r12\npush %r13\npush %r14\npush %r15\nsub $168,%rsp\n"
"movups %xmm6,(%rsp)\nmovups %xmm7,16(%rsp)\nmovups %xmm8,32(%rsp)\nmovups %xmm9,48(%rsp)\nmovups %xmm10,64(%rsp)\n"
"movups %xmm11,80(%rsp)\nmovups %xmm12,96(%rsp)\nmovups %xmm13,112(%rsp)\nmovups %xmm14,128(%rsp)\nmovups %xmm15,144(%rsp)\n"
"mov %rcx,g_cpu(%rip)\nmov %rdx,g_fn(%rip)\nmov %rsp,g_rsp(%rip)\n"
"test %r8d,%r8d\njnz 1f\nsub $32,%rsp\ncall *%rdx\nadd $32,%rsp\njmp run_recover\n"
"1:\nmov %rcx,%rax\n"
"movups 128(%rax),%xmm0\nmovups 144(%rax),%xmm1\nmovups 160(%rax),%xmm2\nmovups 176(%rax),%xmm3\n"
"movups 192(%rax),%xmm4\nmovups 208(%rax),%xmm5\nmovups 224(%rax),%xmm6\nmovups 240(%rax),%xmm7\n"
"movups 256(%rax),%xmm8\nmovups 272(%rax),%xmm9\nmovups 288(%rax),%xmm10\nmovups 304(%rax),%xmm11\n"
"movups 320(%rax),%xmm12\nmovups 336(%rax),%xmm13\nmovups 352(%rax),%xmm14\nmovups 368(%rax),%xmm15\n"
"mov 8(%rax),%rcx\nmov 16(%rax),%rdx\nmov 24(%rax),%rbx\nmov 32(%rax),%rsp\nmov 40(%rax),%rbp\nmov 48(%rax),%rsi\nmov 56(%rax),%rdi\n"
"mov 64(%rax),%r8\nmov 72(%rax),%r9\nmov 80(%rax),%r10\nmov 88(%rax),%r11\nmov 96(%rax),%r12\nmov 104(%rax),%r13\nmov 112(%rax),%r14\nmov 120(%rax),%r15\n"
"mov (%rax),%rax\ncall *g_fn(%rip)\n"
"mov %rax,g_rax(%rip)\nmov g_cpu(%rip),%rax\n"
"mov %rcx,8(%rax)\nmov %rdx,16(%rax)\nmov %rbx,24(%rax)\nmov %rsp,32(%rax)\nmov %rbp,40(%rax)\nmov %rsi,48(%rax)\nmov %rdi,56(%rax)\n"
"mov %r8,64(%rax)\nmov %r9,72(%rax)\nmov %r10,80(%rax)\nmov %r11,88(%rax)\nmov %r12,96(%rax)\nmov %r13,104(%rax)\nmov %r14,112(%rax)\nmov %r15,120(%rax)\n"
"mov g_rax(%rip),%rcx\nmov %rcx,(%rax)\n"
"movups %xmm0,128(%rax)\nmovups %xmm1,144(%rax)\nmovups %xmm2,160(%rax)\nmovups %xmm3,176(%rax)\n"
"movups %xmm4,192(%rax)\nmovups %xmm5,208(%rax)\nmovups %xmm6,224(%rax)\nmovups %xmm7,240(%rax)\n"
"movups %xmm8,256(%rax)\nmovups %xmm9,272(%rax)\nmovups %xmm10,288(%rax)\nmovups %xmm11,304(%rax)\n"
"movups %xmm12,320(%rax)\nmovups %xmm13,336(%rax)\nmovups %xmm14,352(%rax)\nmovups %xmm15,368(%rax)\n"
".globl run_recover\nrun_recover:\nmov g_rsp(%rip),%rsp\ncld\n"
"movups (%rsp),%xmm6\nmovups 16(%rsp),%xmm7\nmovups 32(%rsp),%xmm8\nmovups 48(%rsp),%xmm9\nmovups 64(%rsp),%xmm10\n"
"movups 80(%rsp),%xmm11\nmovups 96(%rsp),%xmm12\nmovups 112(%rsp),%xmm13\nmovups 128(%rsp),%xmm14\nmovups 144(%rsp),%xmm15\n"
"add $168,%rsp\npop %r15\npop %r14\npop %r13\npop %r12\npop %rsi\npop %rdi\npop %rbp\npop %rbx\nret\n");

static LONG CALLBACK on_fault(EXCEPTION_POINTERS *e) {
    if (!active || GetCurrentThreadId() != GetThreadId(main_thread)) return EXCEPTION_CONTINUE_SEARCH;
    faulted = 1; active = 0; fcode = e->ExceptionRecord->ExceptionCode; frip = e->ContextRecord->Rip; frsp = e->ContextRecord->Rsp;
    faddr = e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0;
    e->ContextRecord->Rip = (DWORD64)run_recover;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static DWORD WINAPI watchdog(void *x) {
    (void)x;
    for (;;) {
        LONG64 t = ticket; Sleep(100);
        if (!active || ticket != t) continue;
        SuspendThread(main_thread);
        if (active && ticket == t) {
            CONTEXT c; c.ContextFlags = CONTEXT_CONTROL;
            if (GetThreadContext(main_thread, &c)) { c.Rip = (DWORD64)run_recover; faulted = 2; active = 0; SetThreadContext(main_thread, &c); }
        }
        ResumeThread(main_thread);
    }
}
static int guarded(cpu *c, void *fn, int native) {
    faulted = 0; ticket++; active = 1; run_guarded(c, fn, native); active = 0; return faulted;
}
void rt_trap(cpu *c, uint32_t rva, const char *why) { (void)c; (void)rva; (void)why; __builtin_trap(); }
void rt_dispatch(cpu *c, uint64_t t) { (void)c; (void)t; __builtin_trap(); }
void rt_cpuid(cpu *c) { (void)c; __builtin_trap(); }

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); int trials = atoi(argv[2]); unsigned first = argc > 3 ? atoi(argv[3]) : 0;
    struct { uint64_t base; uint32_t size, nrel; } h;
    if (!f || fread(&h, 16, 1, f) != 1) return 2;
    uint32_t *rel = malloc(h.nrel * 4ull);
    const char *recname = getenv("RECORD"); FILE *rf = recname ? fopen(recname, "wb") : 0;
    IMG = VirtualAlloc(rf ? (void *)FIX_IMG : 0, h.size, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (fread(rel, 4, h.nrel, f) != h.nrel || fread(IMG, 1, h.size, f) != h.size) return 2;
    for (uint32_t i = 0; i < h.nrel; i++) *(uint64_t *)(IMG + rel[i]) += (uint64_t)IMG - h.base;
    DWORD old; if (!VirtualProtect(IMG, h.size, PAGE_EXECUTE_READ, &old)) return 2;
    /* runaway block writes must fault before they reach anything of ours */
    uint8_t *zone = VirtualAlloc(rf ? (void *)FIX_ZONE : 0, (8ull << 30) + ARENA, MEM_RESERVE, PAGE_NOACCESS);
    arena = zone ? VirtualAlloc(zone + (4ull << 30), ARENA, MEM_COMMIT, PAGE_READWRITE) : 0;
    if (!arena || !IMG || (rf && (IMG != (uint8_t *)FIX_IMG || zone != (uint8_t *)FIX_ZONE))) return 2;
    uint8_t *init = malloc(ARENA), *after = malloc(ARENA);
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    AddVectoredExceptionHandler(1, on_fault); CreateThread(0, 0, watchdog, 0, 0, 0);
    unsigned long long ran = 0, both = 0, bad = 0, slow = 0; unsigned okfns = 0, badfns = 0, onlyfault = 0;
    for (unsigned t = first; t < ntests; t++) {
        unsigned good = 0, wrong = 0;
        fprintf(stderr, "@%u\n", t); fflush(stderr);
        for (int k = 0; k < trials && !wrong; k++) {
            cpu c0; make_input(tests[t].rva, k, init, &c0);
            cpu a = c0, b = c0;
            memcpy(arena, init, ARENA);
            int fa = guarded(&a, IMG + tests[t].rva, 1);
            DWORD ac = fcode; uint64_t aip = frip - (uint64_t)IMG, aad = faddr, asp = frsp;
            memcpy(after, arena, ARENA);
            if (rf) {
                rec x = { .rva = tests[t].rva, .trial = k, .fault = fa, .ret = *(uint64_t *)(after + ARENA - 4096 - 8) };
                static rec_diff d[ARENA / 8]; memcpy(x.r, a.r, sizeof x.r); memcpy(x.v, a.v, sizeof x.v);
                for (int i = 0; !fa && i < ARENA / 8; i++) if (((uint64_t *)init)[i] != ((uint64_t *)after)[i]) d[x.ndiff++] = (rec_diff){ i, ((uint64_t *)after)[i] };
                fwrite(&x, sizeof x, 1, rf); fwrite(d, sizeof *d, x.ndiff, rf); ran++; good++; continue;
            }
            memcpy(arena, init, ARENA);
            b.r[4] -= 8; *(uint64_t *)b.r[4] = *(uint64_t *)(after + ARENA - 4096 - 8);    /* same return address */
            int fb = guarded(&b, (void *)tests[t].fn, 0);
            ran++;
            if (fa == 2 || fb == 2) { slow++; continue; }
            if (fa && fb) { both++; continue; }
            const char *what = 0; int where = 0;
            if (fa != fb) what = fa ? "only original faulted" : "only translation faulted";
            for (int i = 0; !what && i < 16; i++) if ((ALL_REGS || 0xf0e9 >> i & 1) && a.r[i] != b.r[i] && !nan2(a.r[i], b.r[i])) what = "register", where = i;
            for (int i = 0; !what && i < 32; i++) if ((ALL_REGS || i < 2 || i >= 12) && a.v[i / 2].q[i & 1] != b.v[i / 2].q[i & 1] && !nan2(a.v[i / 2].q[i & 1], b.v[i / 2].q[i & 1])) what = "xmm", where = i / 2;
            if (!what && memcmp(after, arena, ARENA))
                for (int i = 0; !what && i < ARENA / 8; i++) { uint64_t x = ((uint64_t *)after)[i], y = ((uint64_t *)arena)[i]; if (x != y && !nan2(x, y)) what = i < DATA / 8 ? "memory" : "stack", where = i * 8; }
            if (what) { wrong++; bad++; printf("MISMATCH f_%x trial %d: %s %d", tests[t].rva, k, what, where);
                if (fa) printf(" code %lx at %llx addr %llx rsp&15 %llu", ac, aip, aad, asp & 15); printf("\n"); } else good++;
        }
        if (wrong) badfns++; else if (good) okfns++; else onlyfault++;
        printf("FN %s %x\n", wrong ? "bad" : good ? "ok" : "fault", tests[t].rva); fflush(stdout);
    }
    if (rf) fclose(rf);
    printf("DONE %llu %llu %llu\n", ran, both, slow); fflush(stdout); ExitProcess(badfns != 0);
}
