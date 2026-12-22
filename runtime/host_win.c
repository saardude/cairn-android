/* Windows x64 host for a translated GameAssembly.dll. Development tool: proves on a PC that the
 * translated code can bring up IL2CPP before the Android host exists.
 *
 * The guest image is mapped WITHOUT execute permission, so none of the original machine code can run:
 * when Windows calls a guest function pointer (thread start, callbacks) the fault handler routes the
 * call into the translation.
 *
 * usage: host <image.bin> <folder with baselib.dll> <il2cpp_data folder> [test ...]
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <intrin.h>
#include "guest.h"
#include "unwind.h"

uint8_t *IMG;
static uint32_t img_size;
static wchar_t dll_path[MAX_PATH];
static int verbose; static volatile unsigned thrown;
#ifdef RT_TRACE
_Thread_local uint32_t rt_ring[256]; _Thread_local uint8_t rt_ringpos;
#endif

/* ---------------------------------------------------------------- failure reports */
static const char *export_at(uint32_t rva) {
    for (const guest_export *e = guest_exports; e->name; e++) if (e->rva == rva) return e->name;
    return "";
}
static void die(cpu *c, const char *what, uint64_t a) {
    fflush(stdout);
    fprintf(stderr, "STOP: %s %llx (thread %lu)\n", what, (unsigned long long)a, GetCurrentThreadId());
#ifdef RT_TRACE
    fprintf(stderr, "last functions entered, newest first:");
    for (int i = 1; i <= 24; i++) { uint32_t r = rt_ring[(uint8_t)(rt_ringpos - i)]; fprintf(stderr, " %x%s%s", r, *export_at(r) ? "=" : "", export_at(r)); }
    fprintf(stderr, "\n");
#endif
    if (c) {
        fprintf(stderr, "guest return addresses on the stack:");
        for (int i = 0, n = 0; i < 400 && n < 20; i++) {
            uint64_t v; SIZE_T got;
            if (!ReadProcessMemory(GetCurrentProcess(), (void *)(c->r[4] + 8 * i), &v, 8, &got)) break;
            if (v - (uint64_t)IMG < img_size && v - (uint64_t)IMG > 0x1000 && v - (uint64_t)IMG < 0x5600000) { fprintf(stderr, " %llx", (unsigned long long)(v - (uint64_t)IMG)); n++; }
        }
        fprintf(stderr, "\n");
    }
    fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 3);
}
void rt_missing(cpu *c, uint32_t rva) { die(c, "call to a function outside the translated sections", rva); }
void rt_trap(cpu *c, uint32_t rva, const char *why) { fprintf(stderr, "trap: %s\n", why); die(c, "trap at", rva); }

void rt_cpuid(cpu *c) {
    int r[4], leaf = (int)c->r[0], sub = (int)c->r[1];
    __cpuidex(r, leaf, sub);
    if (leaf == 1) r[2] &= ~(1 << 20 | 1 << 28 | 1 << 27 | 1 << 26 | 1 << 12 | 1 << 29);                    /* SSE4.2 (pcmpistri) AVX OSXSAVE XSAVE FMA F16C */
    if (leaf == 7 && !sub) { r[1] &= ~(1 << 3 | 1 << 5 | 1 << 8 | 0xdc230000); r[2] = 0; r[3] = 0; } /* BMI1 AVX2 BMI2 AVX-512 */
    c->r[0] = (uint32_t)r[0]; c->r[3] = (uint32_t)r[1]; c->r[1] = (uint32_t)r[2]; c->r[2] = (uint32_t)r[3];
}

/* ---------------------------------------------------------------- threads */
static _Thread_local cpu *cur;
enum { GUEST_STACK = 4 << 20 };
static void rt_guest(cpu *c, uint64_t target);
static uint64_t call_guest(uint64_t target, uint64_t a, uint64_t b, uint64_t d, uint64_t e);
static volatile LONG process_attached;

/* The garbage collector stops other threads, takes their (real) rsp and scans from there to the top of their stack.
 * So that it finds the guest's stack and registers as well, both live inside the host thread's own stack: any host
 * frames still holding guest values are below them. The collecting thread scans from the guest's rsp; by then every
 * value in an outer host frame has been written back, because a function that can reach an indirect call counts as
 * reading all preserved registers (reglocal.py). */
static cpu *rt_setup(cpu *c, uint8_t *stack);
static cpu *rt_current(void) {
    if (cur) return cur;                                        /* a thread Windows made: its values are not seen by the collector */
    return rt_setup(_aligned_malloc(sizeof(cpu), 64), VirtualAlloc(0, GUEST_STACK, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
}
typedef struct { uint64_t fn, arg; } start_info;
static __attribute__((noinline)) DWORD run_on_own_stack(uint64_t (*fn)(void *), void *arg) {
    struct { _Alignas(64) uint8_t stack[GUEST_STACK]; cpu c; } area;
    for (size_t i = sizeof area; i >= 4096; i -= 4096) ((volatile uint8_t *)&area)[i - 4096] = 0;       /* commit top down */
    rt_setup(&area.c, area.stack);
    DWORD r = (DWORD)fn(arg);
    cur = 0;                                                    /* DLL_THREAD_DETACH is not sent yet */
    return r;
}
static uint64_t start_guest(void *x) { start_info s = *(start_info *)x; free(x); return call_guest(s.fn, s.arg, 0, 0, 0); }
static DWORD WINAPI thread_main(void *x) { return run_on_own_stack(start_guest, x); }
static HANDLE WINAPI my_CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T size, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD fl, LPDWORD id) {
    if ((uint64_t)fn - (uint64_t)IMG >= img_size) return CreateThread(sa, size, fn, arg, fl, id);
    start_info *s = malloc(sizeof *s); s->fn = (uint64_t)fn; s->arg = (uint64_t)arg;
    return CreateThread(sa, 64 << 20, thread_main, s, fl | STACK_SIZE_PARAM_IS_A_RESERVATION, id);
}

static cpu *rt_setup(cpu *c, uint8_t *stack) {
    memset(c, 0, sizeof *c);
    uint64_t *teb = calloc(1, 0x2000), *slots = calloc(64, 8);
    uint8_t *tls = calloc(1, guest.tls_size + 64);
    memcpy(tls, IMG + guest.tls_data, guest.tls_size);
    slots[0] = (uint64_t)tls;                                   /* the guest's TLS index is 0 */
    teb[1] = (uint64_t)stack + GUEST_STACK; teb[2] = (uint64_t)stack; teb[6] = (uint64_t)teb; teb[0x58 / 8] = (uint64_t)slots;
    teb[0x40 / 8] = GetCurrentProcessId(); teb[0x48 / 8] = GetCurrentThreadId();
    c->gs_base = (uint64_t)teb;
    c->r[4] = (uint64_t)stack + GUEST_STACK - 4096;
    cur = c;
    if (process_attached) {                                     /* a thread Windows started: tell the guest DLL */
        for (uint64_t *cb = (uint64_t *)(IMG + guest.tls_callbacks); *cb; cb++) call_guest(*cb, (uint64_t)IMG, DLL_THREAD_ATTACH, 0, 0);
        call_guest((uint64_t)IMG + guest.entry, (uint64_t)IMG, DLL_THREAD_ATTACH, 0, 0);
    }
    return c;
}

/* ---------------------------------------------------------------- guest -> guest and guest -> Windows */
static uint32_t *page_first;                                    /* index of the first function at or after each 4 KB page */
static void index_functions(void) {
    uint32_t pages = (img_size >> 12) + 2, k = 0;
    page_first = malloc(pages * 4);
    for (uint32_t p = 0; p < pages; p++) { while (k < guest_nfns && guest_fns[k].rva < p << 12) k++; page_first[p] = k; }
}
static void rt_guest(cpu *c, uint64_t target) {
    uint32_t rva = (uint32_t)(target - (uint64_t)IMG);
    for (uint32_t k = page_first[rva >> 12]; k < guest_nfns && guest_fns[k].rva <= rva; k++)
        if (guest_fns[k].rva == rva) { guest_fns[k].fn(c); return; }
    die(c, "indirect call to an unknown function", rva);
}

typedef struct { uint64_t fn, r[4]; xmm v[4]; uint64_t *stack, rax; xmm xmm0; } native_call;
void call_native(native_call *n);
__asm__(".globl call_native\ncall_native:\n"
"push %rbx\npush %rsi\npush %rdi\nsub $176,%rsp\nmov %rcx,%rbx\n"
"mov 104(%rbx),%rsi\nlea 32(%rsp),%rdi\nmov $16,%ecx\ncld\nrep movsq\n"      /* 16 stack arguments */
"mov 8(%rbx),%rcx\nmov 16(%rbx),%rdx\nmov 24(%rbx),%r8\nmov 32(%rbx),%r9\n"
"movups 40(%rbx),%xmm0\nmovups 56(%rbx),%xmm1\nmovups 72(%rbx),%xmm2\nmovups 88(%rbx),%xmm3\n"
"call *(%rbx)\nmov %rax,112(%rbx)\nmovups %xmm0,120(%rbx)\nadd $176,%rsp\npop %rdi\npop %rsi\npop %rbx\nret\n");
_Static_assert(offsetof(native_call, v) == 40 && offsetof(native_call, stack) == 104 && offsetof(native_call, xmm0) == 120, "layout");

static struct { uint64_t fn; const char *name; } names[1024]; static int nnames;
void rt_dispatch(cpu *c, uint64_t target) {
    if (target - (uint64_t)IMG < img_size) { rt_guest(c, target); return; }
    if (target < 0x10000) die(c, "call through a null pointer", target);
    if (verbose) for (int i = 0; i < nnames; i++) if (names[i].fn == target) { fprintf(stderr, "  win: %s(%llx, %llx, %llx, %llx)\n", names[i].name, (unsigned long long)c->r[1], (unsigned long long)c->r[2], (unsigned long long)c->r[8], (unsigned long long)c->r[9]); break; }
    native_call n = { .fn = target, .r = { c->r[1], c->r[2], c->r[8], c->r[9] }, .stack = (uint64_t *)(c->r[4] + 0x28) };
    memcpy(n.v, c->v, sizeof n.v);
    call_native(&n);
    c->r[0] = n.rax; c->v[0] = n.xmm0; c->r[4] += 8;
}

/* ---------------------------------------------------------------- Windows -> guest */
typedef struct { uint64_t r[4]; xmm v[4]; uint64_t target; uint64_t *stack; xmm xmm0; } reverse_call;
__attribute__((used)) uint64_t rt_reverse(reverse_call *a) {
    cpu *c = rt_current();
    uint64_t rsp = c->r[4];
    c->r[4] = (rsp - 256 & ~15ull) - 32 - 16 * 8;
    memcpy((void *)(c->r[4] + 32), a->stack, 16 * 8);
    c->r[1] = a->r[0]; c->r[2] = a->r[1]; c->r[8] = a->r[2]; c->r[9] = a->r[3];
    memcpy(c->v, a->v, sizeof a->v);
    push64(c, 0);
    rt_guest(c, a->target);
    c->r[4] = rsp; a->xmm0 = c->v[0];
    return c->r[0];
}
extern char reverse_stub[];
__asm__(".globl reverse_stub\nreverse_stub:\n"                   /* target in r11, everything else as at the call */
"lea 40(%rsp),%rax\nsub $184,%rsp\nmov %rcx,32(%rsp)\nmov %rdx,40(%rsp)\nmov %r8,48(%rsp)\nmov %r9,56(%rsp)\n"
"movups %xmm0,64(%rsp)\nmovups %xmm1,80(%rsp)\nmovups %xmm2,96(%rsp)\nmovups %xmm3,112(%rsp)\n"
"mov %r11,128(%rsp)\nmov %rax,136(%rsp)\nlea 32(%rsp),%rcx\ncall rt_reverse\nmovups 144(%rsp),%xmm0\nadd $184,%rsp\nret\n");

static uint64_t call_guest(uint64_t t, uint64_t a, uint64_t b, uint64_t d, uint64_t e) {
    uint64_t none[16] = {0};
    reverse_call r = { .r = { a, b, d, e }, .target = t, .stack = none };
    return rt_reverse(&r);
}
static LONG CALLBACK on_fault(EXCEPTION_POINTERS *e) {
    EXCEPTION_RECORD *x = e->ExceptionRecord; CONTEXT *k = e->ContextRecord;
    if (x->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && x->ExceptionInformation[0] == 8 && k->Rip - (uint64_t)IMG < img_size) {
        k->R11 = k->Rip; k->Rip = (DWORD64)reverse_stub; return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (x->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || x->ExceptionCode == EXCEPTION_ILLEGAL_INSTRUCTION ||
        x->ExceptionCode == EXCEPTION_STACK_OVERFLOW || x->ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO) {
        fprintf(stderr, "fault %lx, address %llx, host rip %llx\n", x->ExceptionCode, (unsigned long long)x->ExceptionInformation[1], (unsigned long long)k->Rip);
        die(cur, "crash", x->ExceptionInformation[1]);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

/* ---------------------------------------------------------------- replaced Windows functions */
static BOOL WINAPI my_GetModuleHandleExW(DWORD fl, LPCWSTR n, HMODULE *m) {
    if (fl & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS && (uint64_t)n - (uint64_t)IMG < img_size) { *m = (HMODULE)IMG; return TRUE; }
    return GetModuleHandleExW(fl, n, m);
}
static DWORD WINAPI my_GetModuleFileNameW(HMODULE m, LPWSTR b, DWORD n) {
    if ((uint8_t *)m != IMG) return GetModuleFileNameW(m, b, n);
    wcsncpy(b, dll_path, n); return (DWORD)wcslen(dll_path);
}
static PVOID WINAPI my_RtlPcToFileHeader(PVOID pc, PVOID *base) {
    if ((uint64_t)pc - (uint64_t)IMG < img_size) return *base = IMG;
    return RtlPcToFileHeader(pc, base);
}
static USHORT WINAPI my_CaptureStackBackTrace(ULONG s, ULONG n, PVOID *b, PULONG h) { (void)s; (void)n; (void)b; if (h) *h = 0; return 0; }
static void WINAPI my_RaiseException(DWORD code, DWORD fl, DWORD n, const ULONG_PTR *a) {
    if (code == 0x406D1388) return;                             /* SetThreadName */
    thrown++;
    rt_raise(cur, code, fl, n, (const uint64_t *)a);
}
void rt_unhandled(cpu *c, guest_exc *r, const char *why) {
    fprintf(stderr, "unhandled exception %x: %s", r->code, why);
    if (r->code == 0xE06D7363 && r->nparams >= 4 && r->info[2]) {   /* MSVC C++ throw: print the thrown type's name */
        uint8_t *b = (uint8_t *)r->info[3]; uint32_t *ti = (uint32_t *)r->info[2], *cta = (uint32_t *)(b + ti[3]), *ct = (uint32_t *)(b + cta[1]);
        fprintf(stderr, ", type %s", (char *)(b + ct[1]) + 16);
    }
    fprintf(stderr, "\n"); die(c, "exception", r->code);
}
static void WINAPI my_RtlUnwindEx(void *fr, void *ip, void *rec, void *ret, void *ctx, void *h) { (void)ctx; (void)h; rt_unwind_ex(cur, (uint64_t)fr, (uint64_t)ip, rec, (uint64_t)ret); }
static void WINAPI my_RtlUnwind(void *fr, void *ip, void *rec, void *ret) { rt_unwind_ex(cur, (uint64_t)fr, (uint64_t)ip, rec, (uint64_t)ret); }
static void WINAPI my_RtlCaptureContext(void *x) { rt_capture(cur, x); }
static const void *WINAPI my_RtlLookupFunctionEntry(uint64_t pc, uint64_t *b, void *h) { (void)h; *b = (uint64_t)IMG; return rt_lookup(pc); }
static uint64_t WINAPI my_RtlVirtualUnwind(uint32_t t, uint64_t b, uint64_t pc, const void *f, void *x, uint64_t *d, uint64_t *fr, void *p) { (void)b; (void)p; return rt_virtual_unwind(t, pc, f, x, d, fr); }

/* Compare our frame unwinder with the one in Windows, on every function of the image. */
static int unwind_selftest(void) {
    static uint64_t area[1 << 16]; unsigned same = 0, diff = 0, skipped = 0;
    for (size_t i = 0; i < sizeof area / 8; i++) area[i] = (uint64_t)&area[(i * 7919) % 32768 + 8192] & ~15ull;
    for (uint32_t k = 0; k + 12 <= guest.pdata_size; k += 12) {
        uint32_t *e = (uint32_t *)(IMG + guest.pdata + k);
        if (!e[0] || e[2] & 1) continue;
        uint32_t pc = e[0] + IMG[e[2] + 1]; uint8_t *p = IMG + pc;      /* first instruction after the prologue */
        if (pc >= e[1] || (*p >= 0x58 && *p <= 0x5f) || (*p == 0x41 && p[1] >= 0x58 && p[1] <= 0x5f) || *p == 0xc3 || *p == 0xf3 || *p == 0xe9 || *p == 0xeb || *p == 0xff ||
            (*p >= 0x48 && *p <= 0x4d && (p[1] == 0x83 || p[1] == 0x81 || p[1] == 0x8d || p[1] == 0xff))) { skipped++; continue; }   /* could be read as an epilogue */
        guest_ctx a; memset(&a, 0, sizeof a);
        for (int i = 0; i < 16; i++) *(uint64_t *)(a.b + 0x78 + 8 * i) = (uint64_t)&area[8192 + 64 * i];
        *(uint64_t *)(a.b + 0xf8) = (uint64_t)IMG + pc; *(uint32_t *)(a.b + 0x30) = 0x10000b;
        guest_ctx b = a; uint64_t da = 0, db = 0, fa = 0, fb = 0;
        uint64_t ha = rt_virtual_unwind(3, (uint64_t)IMG + pc, e, &a, &da, &fa);
        uint64_t hb = (uint64_t)RtlVirtualUnwind(3, (uint64_t)IMG, (uint64_t)IMG + pc, (PRUNTIME_FUNCTION)e, (PCONTEXT)&b, (void **)&db, &fb, 0);
        if (ha != hb || fa != fb || (ha && da != db) || memcmp(a.b + 0x78, b.b + 0x78, 0x88) || memcmp(a.b + 0x1a0, b.b + 0x1a0, 256)) { if (diff++ < 5) printf("      unwind differs at %x\n", pc); } else same++;
    }
    printf("%s  frame unwinder agrees with Windows: %u same, %u different, %u skipped\n", diff ? "FAIL" : "PASS", same, diff, skipped); fflush(stdout);
    return diff == 0;
}
static void WINAPI my_ExitProcess(UINT code) { die(cur, "guest called ExitProcess", code); }
static BOOL WINAPI my_TerminateProcess(HANDLE h, UINT code) { (void)h; die(cur, "guest called TerminateProcess", code); return FALSE; }

static const struct { const char *name; void *fn; } replaced[] = {
    { "GetModuleHandleExW", my_GetModuleHandleExW }, { "GetModuleFileNameW", my_GetModuleFileNameW }, { "RtlPcToFileHeader", my_RtlPcToFileHeader },
    { "RtlCaptureStackBackTrace", my_CaptureStackBackTrace }, { "RaiseException", my_RaiseException }, { "RtlUnwindEx", my_RtlUnwindEx },
    { "RtlUnwind", my_RtlUnwind }, { "RtlCaptureContext", my_RtlCaptureContext }, { "RtlLookupFunctionEntry", my_RtlLookupFunctionEntry },
    { "RtlVirtualUnwind", my_RtlVirtualUnwind }, { "CreateThread", my_CreateThread }, { "ExitProcess", my_ExitProcess }, { "TerminateProcess", my_TerminateProcess }, { 0 } };

/* ---------------------------------------------------------------- start-up */
static int load(const char *image, const char *game) {
    struct { uint64_t base; uint32_t size, nrel; } h;
    FILE *f = fopen(image, "rb");
    if (!f || fread(&h, 16, 1, f) != 1) return fprintf(stderr, "cannot read %s\n", image), 0;
    uint32_t *rel = malloc(h.nrel * 4ull);
    img_size = h.size;
    IMG = VirtualAlloc(0, h.size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (fread(rel, 4, h.nrel, f) != h.nrel || fread(IMG, 1, h.size, f) != h.size) return 0;
    fclose(f);
    for (uint32_t i = 0; i < h.nrel; i++) *(uint64_t *)(IMG + rel[i]) += (uint64_t)IMG - h.base;
    free(rel);
    swprintf(dll_path, MAX_PATH, L"%hs\\GameAssembly.dll", game);
    int missing = 0;
    for (const guest_import *i = guest_imports; i->dll; i++) {
        char path[MAX_PATH]; void *p = 0;
        if (!_stricmp(i->dll, "baselib.dll")) snprintf(path, sizeof path, "%s\\baselib.dll", game); else snprintf(path, sizeof path, "%s", i->dll);
        HMODULE m = LoadLibraryA(path);
        for (int k = 0; i->name && replaced[k].name; k++) if (!strcmp(i->name, replaced[k].name)) p = replaced[k].fn;
        if (!p && m) p = (void *)GetProcAddress(m, i->name ? i->name : (const char *)(uintptr_t)i->ordinal);
        if (!p) { fprintf(stderr, "missing import %s!%s\n", i->dll, i->name ? i->name : "#"); missing++; }
        *(uint64_t *)(IMG + i->iat) = (uint64_t)p;
        if (i->name && nnames < 1024) { names[nnames].fn = (uint64_t)p; names[nnames++].name = i->name; }
    }
    *(uint32_t *)(IMG + guest.tls_index) = 0;
    index_functions();
    rt_unwind_add(0, guest.pdata, guest.pdata_size);
    return missing == 0;
}
static uint64_t ex(const char *name, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, name)) return call_guest((uint64_t)IMG + e->rva, a, b, c, d);
    fprintf(stderr, "no export %s\n", name); exit(2);
}
#define EX(n, ...) EX_(n, __VA_ARGS__, 0, 0, 0, 0)
#define EX_(n, a, b, c, d, ...) ex(n, (uint64_t)(a), (uint64_t)(b), (uint64_t)(c), (uint64_t)(d))

int il2cpp_tests(uint64_t (*call)(const char *, uint64_t, uint64_t, uint64_t, uint64_t), int argc, char **argv);
static int g_argc; static char **g_argv;
typedef struct { uint64_t (*fn)(void *); void *arg; } host_start;
static DWORD WINAPI host_thread(void *x) { host_start s = *(host_start *)x; return run_on_own_stack(s.fn, s.arg); }
void host_run_threads(uint64_t (*fn)(void *), int n) {
    HANDLE h[16]; host_start s[16];
    for (int i = 0; i < n; i++) { s[i].fn = fn; s[i].arg = (void *)(intptr_t)i; h[i] = CreateThread(0, 64 << 20, host_thread, &s[i], STACK_SIZE_PARAM_IS_A_RESERVATION, 0); }
    WaitForMultipleObjects(n, h, TRUE, INFINITE);
    for (int i = 0; i < n; i++) CloseHandle(h[i]);
}
/* C runtime routines that no exported function reaches: fmod=<rva> powf=<rva> on the command line.
 * The translation is compared bit for bit with the original machine code, which may run only here. */
static double call_dd(uint32_t rva, double a, double b, int single) {
    uint64_t none[16] = {0}; reverse_call r = { .target = (uint64_t)IMG + rva, .stack = none };
    if (single) { r.v[0].f[0] = (float)a; r.v[1].f[0] = (float)b; } else { r.v[0].d[0] = a; r.v[1].d[0] = b; }
    rt_reverse(&r); return single ? r.xmm0.f[0] : r.xmm0.d[0];
}
void crt_hashes(double (*dd)(uint32_t, double, double, int), int argc, char **argv);
static int crt_tests(int argc, char **argv) {
    int failed = 0; DWORD old; VirtualProtect(IMG + 0x1000, 0x6cb000, PAGE_EXECUTE_READ, &old);
    for (int k = 0; k < argc; k++) {
        int single = !strncmp(argv[k], "powf=", 5), bad = 0, n = 200000; if (!single && strncmp(argv[k], "fmod=", 5)) continue;
        uint32_t rva = strtoul(argv[k] + 5, 0, 16); uint64_t s = 88172645463325252ull;
        for (int i = 0; i < n; i++) {
            s ^= s << 13; s ^= s >> 7; s ^= s << 17;
            double x = ((int64_t)s >> 12) * pow(2, (int)(s % 60) - 45), y = ((int64_t)(s * 2654435761u) >> 12) * pow(2, (int)(s >> 8 & 63) - 60), got, want;
            if (i % 1000 == 0) x = i % 3000 ? INFINITY : 0;
            if (i % 1000 == 1) y = i % 3000 == 1 ? NAN : 0;
            if (single) { x = (float)(i % 7 ? fabs(x) / 4e9 + 1e-3 : x); y = (float)(i % 7 ? fmod(y, 12) : rint(fmod(y, 9)));
                          got = call_dd(rva, x, y, 1); want = ((float (*)(float, float))(IMG + rva))((float)x, (float)y); }
            else { got = call_dd(rva, x, y, 0); want = ((double (*)(double, double))(IMG + rva))(x, y); }
            if (!memcmp(&got, &want, 8) || (got != got && want != want)) continue;
            if (!bad++) printf("      %.17g, %.17g gives %.17g, original %.17g\n", x, y, got, want);
        }
        printf("%s  %.4s equals the original machine code (%d of %d differ)\n", bad ? "FAIL" : "PASS", argv[k], bad, n); fflush(stdout); failed += bad != 0;
    }
    VirtualProtect(IMG + 0x1000, 0x6cb000, old, &old);
    return failed;
}
static uint64_t guest_main(void *x) {
    (void)x;
    LARGE_INTEGER fq, a, b; QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&a);
    for (uint64_t *cb = (uint64_t *)(IMG + guest.tls_callbacks); *cb; cb++) call_guest(*cb, (uint64_t)IMG, DLL_PROCESS_ATTACH, 0, 0);
    uint64_t r = call_guest((uint64_t)IMG + guest.entry, (uint64_t)IMG, DLL_PROCESS_ATTACH, 0, 0);
    process_attached = 1;
    printf("DllMain returned %u\n", (unsigned)r); fflush(stdout);
    if (!(uint32_t)r) return 1;
    EX("il2cpp_set_data_dir", g_argv[3]);
    r = EX("il2cpp_init", "IL2CPP Root Domain");
    QueryPerformanceCounter(&b);
    printf("il2cpp_init returned %u after %.0f ms\n", (unsigned)r, (b.QuadPart - a.QuadPart) * 1000.0 / fq.QuadPart); fflush(stdout);
    if (!(uint32_t)r) return 1;
    crt_hashes(call_dd, g_argc - 4, g_argv + 4);
    int bad = crt_tests(g_argc - 4, g_argv + 4);
    bad |= il2cpp_tests(ex, g_argc - 4, g_argv + 4);
    printf("      exceptions thrown and handled: %u\n", thrown); fflush(stdout);
    return bad;
}
static DWORD WINAPI main_thread(void *x) { return run_on_own_stack(guest_main, x); }
int main(int argc, char **argv) {
    if (argc < 4) return fprintf(stderr, "usage: host <image.bin> <game folder> <il2cpp_data folder>\n"), 2;
    g_argc = argc; g_argv = argv; verbose = getenv("HOST_VERBOSE") != 0;
    AddVectoredExceptionHandler(1, on_fault);
    if (!load(argv[1], argv[2])) return 2;
    printf("mapped %u MB, %u translated functions\n", img_size >> 20, guest_nfns); fflush(stdout);
    if (!unwind_selftest()) return 5;
    HANDLE t = CreateThread(0, 256 << 20, main_thread, 0, STACK_SIZE_PARAM_IS_A_RESERVATION, 0);
    if (WaitForSingleObject(t, 100000) != WAIT_OBJECT_0) { fprintf(stderr, "STOP: timed out\n"); fflush(stdout); TerminateProcess(GetCurrentProcess(), 4); }
    DWORD code; GetExitCodeThread(t, &code); fflush(stdout);
    TerminateProcess(GetCurrentProcess(), code);
}
