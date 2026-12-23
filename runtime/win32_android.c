/* The Windows functions Cairn's GameAssembly.dll imports, written for Android.
 * Every function gets the guest registers. A(n) is the n-th argument of the Windows x64 calling convention.
 * Paths: the guest sees C:\data\... for /data/... */
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <pthread.h>
#include <strings.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <wctype.h>
#include "host_android.h"

#include "shims.h"
extern const shim __start_shims[], __stop_shims[];
enum { E_NOTFOUND = 2, E_PATH = 3, E_ACCESS = 5, E_HANDLE = 6, E_MEMORY = 8, E_NOMORE = 18, E_EXISTS = 183, E_SUPPORT = 50, E_PARAM = 87, E_BUFFER = 122, E_NOTEMPTY = 145, E_PROC = 127, E_ENV = 203, E_TIMEOUT = 1460, E_UNMAPPED = 1113 };

static u32 from_errno(void) {
    switch (errno) { case ENOENT: return E_NOTFOUND; case ENOTDIR: return E_PATH; case EACCES: case EPERM: case EROFS: case EISDIR: return E_ACCESS; case EEXIST: return E_EXISTS;
    case ENOTEMPTY: return E_NOTEMPTY; case ENOSPC: return 112; case ENOMEM: return E_MEMORY; case EBADF: return E_HANDLE; default: return E_PARAM; }
}

/* ---------------------------------------------------------------- addresses of these functions as the guest sees them */
static shim extra[256]; static int nextra;                      /* imports nobody has written yet: report them when called */
u64 shim_find(const char *name) {
    for (const shim *s = __start_shims; s < __stop_shims; s++) if (!strcmp(s->name, name)) return SHIM_BASE + 16 * (s - __start_shims);
    return 0;
}
u64 shim_address(const char *dll, const char *name, u32 ordinal) {
    char b[256]; if (!name) { snprintf(b, sizeof b, "%s#%u", dll, ordinal); name = b; }
    if (!strcmp(name, "?Detail_Baselib_Cpu_FeatureData_CpuIdArray@il2cpp_baselib@@3QBUDetail_Baselib_Cpu_FeatureData_CpuId@1@B")) return (u64)calloc(1, 4096);
    if (!strcmp(name, "?Baselib_Timer_TickToNanosecondsConversionFactor@il2cpp_baselib@@3NB")) { double *d = malloc(8); *d = 100.0; return (u64)d; }
    u64 a = shim_find(name); if (a) return a;
    if (nextra == 256) abort();
    extra[nextra].name = strdup(name); return SHIM_BASE + 0x100000 + 16 * nextra++;
}
void shim_call(cpu *c, u64 t) {
    u64 i = (t - SHIM_BASE) / 16;
    if (i < (u64)(__stop_shims - __start_shims)) {
        const shim *s = &__start_shims[i];
        if (verbose) fprintf(stderr, "  win: %s(%llx, %llx, %llx, %llx)\n", s->name, (long long)c->r[1], (long long)c->r[2], (long long)c->r[8], (long long)c->r[9]);
        s->fn(c); return;
    }
    i -= 0x10000; fprintf(stderr, "Windows function not written yet: %s\n", i < 256 && extra[i].name ? extra[i].name : "?"); die(c, "missing Windows function", t);
}

/* ---------------------------------------------------------------- text */
static int wlen(const u16 *s) { int n = 0; while (s[n]) n++; return n; }
static int put8(u32 v, char *o) {
    if (v < 0x80) { o[0] = v; return 1; } if (v < 0x800) { o[0] = 0xc0 | v >> 6; o[1] = 0x80 | v & 63; return 2; }
    if (v < 0x10000) { o[0] = 0xe0 | v >> 12; o[1] = 0x80 | v >> 6 & 63; o[2] = 0x80 | v & 63; return 3; }
    o[0] = 0xf0 | v >> 18; o[1] = 0x80 | v >> 12 & 63; o[2] = 0x80 | v >> 6 & 63; o[3] = 0x80 | v & 63; return 4;
}
/* returns bytes needed; writes at most cap */
static int to8(const u16 *s, int n, char *d, int cap) {
    int k = 0;
    for (int i = 0; i < n; i++) {
        u32 v = s[i]; if (v >= 0xd800 && v < 0xdc00 && i + 1 < n && s[i + 1] >= 0xdc00 && s[i + 1] < 0xe000) v = 0x10000 + ((v - 0xd800) << 10) + (s[++i] - 0xdc00); else if (v >= 0xd800 && v < 0xe000) v = 0xfffd;
        char b[4]; int m = put8(v, b); if (cap) { if (k + m > cap) return -1; memcpy(d + k, b, m); } k += m;
    }
    return k;
}
static int to16(const u8 *s, int n, u16 *d, int cap, int strict) {
    int k = 0;
    for (int i = 0; i < n;) {
        u32 v = s[i++]; int more = v < 0x80 ? 0 : v >= 0xc2 && v < 0xe0 ? 1 : v >= 0xe0 && v < 0xf0 ? 2 : v >= 0xf0 && v < 0xf5 ? 3 : -1;
        if (more > 0) { u32 w = v & (0x3f >> more); int j = 0; while (j < more && i + j < n && (s[i + j] & 0xc0) == 0x80) w = w << 6 | s[i + j++] & 63;
            if (j < more || (more == 2 && (w < 0x800 || (w >= 0xd800 && w < 0xe000))) || (more == 3 && (w < 0x10000 || w > 0x10ffff))) more = -1; else { v = w; i += j; } }
        if (more < 0) { if (strict) return -2; v = 0xfffd; }
        int m = v >= 0x10000 ? 2 : 1;
        if (cap) { if (k + m > cap) return -1; if (m == 1) d[k] = v; else { d[k] = 0xd800 + ((v - 0x10000) >> 10); d[k + 1] = 0xdc00 + (v & 0x3ff) ; } }
        k += m;
    }
    return k;
}
static const u16 cp1252[32] = { 0x20ac, 0x81, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0x8d, 0x17d, 0x8f, 0x90, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0x9d, 0x17e, 0x178 };
W(MultiByteToWideChar) {
    u32 cp = A32(0); const u8 *s = P(2); int n = (int)A(3), cap = (int)A(5); u16 *d = P(4); if (n < 0) n = strlen((char *)s) + 1;
    if (!n) FAIL(E_PARAM, 0);
    if (cp == 65001) { int k = to16(s, n, d, cap, A32(1) & 8); if (k < 0) FAIL(k == -1 ? E_BUFFER : E_UNMAPPED, 0); RET(k); }
    if (cap) { if (cap < n) FAIL(E_BUFFER, 0); for (int i = 0; i < n; i++) d[i] = s[i] >= 0x80 && s[i] < 0xa0 ? cp1252[s[i] - 0x80] : s[i]; }
    RET(n);
}
W(WideCharToMultiByte) {
    u32 cp = A32(0); const u16 *s = P(2); int n = (int)A(3), cap = (int)A(5); char *d = P(4); u32 *used = P(7); if (n < 0) n = wlen(s) + 1;
    if (used) *used = 0; if (!n) FAIL(E_PARAM, 0);
    if (cp == 65001) { int k = to8(s, n, d, cap); if (k < 0) FAIL(E_BUFFER, 0); RET(k); }
    if (cap) { if (cap < n) FAIL(E_BUFFER, 0);
        for (int i = 0; i < n; i++) { int v = s[i] < 0x80 || (s[i] >= 0xa0 && s[i] < 0x100) ? s[i] : -1; for (int k = 0; v < 0 && k < 32; k++) if (cp1252[k] == s[i]) v = 0x80 + k; if (v < 0) { v = P(6) ? *(char *)P(6) : '?'; if (used) *used = 1; } d[i] = v; } }
    RET(n);
}
static u16 upper(u16 v) { u32 r = v < 128 ? toupper(v) : towupper(v); return r < 0x10000 ? r : v; }
static u16 lower(u16 v) { u32 r = v < 128 ? tolower(v) : towlower(v); return r < 0x10000 ? r : v; }
W(GetStringTypeW) {
    const u16 *s = P(1); int n = (int)A(2); u16 *o = P(3); if (n < 0) n = wlen(s) + 1;
    for (int i = 0; i < n; i++) {
        wint_t v = s[i]; u16 t = 0;
        if (A32(0) == 1) { t = 0x200; if (iswupper(v)) t |= 1; if (iswlower(v)) t |= 2; if (v >= '0' && v <= '9') t |= 4; if (iswspace(v)) t |= 8; if (iswpunct(v)) t |= 0x10; if (iswcntrl(v)) t |= 0x20; if (v == ' ' || v == '\t') t |= 0x40; if (v < 128 && isxdigit(v)) t |= 0x80; if (iswalpha(v)) t |= 0x100; }
        o[i] = t;
    }
    RET(1);
}
static int lcmap(u32 fl, const u16 *s, int n, u16 *d, int cap) {
    if (fl & 0x400) return 0; if (n < 0) n = wlen(s) + 1; if (!cap) return n; if (cap < n) { set_error(E_BUFFER); return 0; }
    for (int i = 0; i < n; i++) d[i] = fl & 0x200 ? upper(s[i]) : fl & 0x100 ? lower(s[i]) : s[i];
    return n;
}
W(LCMapStringEx) { RET(lcmap(A32(1), P(2), (int)A(3), P(4), (int)A(5))); }
W(LCMapStringW) { RET(lcmap(A32(1), P(2), (int)A(3), P(4), (int)A(5))); }
W(CompareStringW) {
    const u16 *a = P(2), *b = P(4); int n = (int)A(3), m = (int)A(5), fold = A32(1) & 1; if (n < 0) n = wlen(a); if (m < 0) m = wlen(b);
    for (int i = 0; i < n && i < m; i++) { u16 x = fold ? lower(a[i]) : a[i], y = fold ? lower(b[i]) : b[i]; if (x != y) RET(x < y ? 1 : 3); }
    RET(n < m ? 1 : n > m ? 3 : 2);
}
static int put16(const char *s, u16 *d, int cap) { int n = strlen(s) + 1; if (!cap) return n; if (cap < n) { set_error(E_BUFFER); return 0; } for (int i = 0; i < n; i++) d[i] = (u8)s[i]; return n; }
W(GetLocaleInfoW) {
    u32 t = A32(1) & 0xffff; const char *s = t == 0x1004 ? "1252" : t == 0xb ? "437" : t == 0x5c ? "en-US" : t == 0x59 ? "en" : t == 0x5a ? "US" : t == 0xe ? "." : t == 0xf ? "," : 0;
    static const char *const day[7] = { "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday" }, *const month[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
    char abbr[4] = ""; if (t >= 0x2a && t < 0x31) s = day[t - 0x2a]; if (t >= 0x31 && t < 0x38) memcpy(abbr, day[t - 0x31], 3), s = abbr; if (t >= 0x38 && t < 0x44) s = month[t - 0x38]; if (t >= 0x44 && t < 0x50) memcpy(abbr, month[t - 0x44], 3), s = abbr;
    if (t == 0x28) s = "AM"; if (t == 0x29) s = "PM"; if (t == 0x1f) s = "M/d/yyyy"; if (t == 0x20) s = "dddd, MMMM d, yyyy"; if (t == 0x1003) s = "h:mm:ss tt"; if (t == 0x1009) s = "1";
    static const struct { u32 t; const char *s; } more[] = { { 0x1001, "English" }, { 0x1002, "United States" }, { 0x10, "3;0" }, { 0x14, "$" }, { 0x15, "USD" }, { 0x16, "." }, { 0x17, "," }, { 0x18, "3;0" }, { 0x19, "2" }, { 0x1a, "2" }, { 0x11, "2" },
        { 0x50, "" }, { 0x51, "-" }, { 0x52, "3" }, { 0x53, "0" }, { 0x54, "1" }, { 0x55, "0" }, { 0x56, "1" }, { 0x57, "0" } };
    for (int i = 0; i < sizeof more / sizeof *more; i++) if (more[i].t == t) s = more[i].s;
    if (!s) { fprintf(stderr, "note: GetLocaleInfoW(%x) not known\n", A32(1)); FAIL(E_PARAM, 0); }
    if (A32(1) & 0x20000000) { if ((int)A(3)) *(u32 *)P(2) = atoi(s); RET(2); }
    RET(put16(s, P(2), (int)A(3)));
}
ALWAYS(GetACP, 1252) ALWAYS(GetOEMCP, 437) ALWAYS(GetThreadLocale, 0x409) ALWAYS(GetUserDefaultLCID, 0x409) ALWAYS(IsValidLocale, 1) ALWAYS(EnumSystemLocalesW, 1) ALWAYS(GetConsoleOutputCP, 437)
W(IsValidCodePage) { u32 p = A32(0); RET(p == 1252 || p == 437 || p == 65001 || p == 20127 || p == 28591); }
W(GetCPInfo) { u8 *i = P(1); memset(i, 0, 20); *(u32 *)i = A32(0) == 65001 ? 4 : 1; i[4] = '?'; RET(1); }

/* ---------------------------------------------------------------- memory */
typedef struct { u64 size, pad; } head;                         /* in front of every heap block, so that HeapSize is exact */
void *heap_new(u64 n, int zero) { if (n > 1ull << 40) return 0; head *h = zero ? calloc(1, n + sizeof *h) : malloc(n + sizeof *h); if (!h) return 0; h->size = n; return h + 1; }
W(HeapAlloc) { RET(heap_new(A(2), A32(1) & 8)); }
W(HeapFree) { if (P(2)) free((head *)P(2) - 1); RET(1); }
W(HeapSize) { RET(((head *)P(2) - 1)->size); }
W(HeapReAlloc) {
    head *h = (head *)P(2) - 1; u64 old = h->size, n = A(3);
    if (A32(1) & 16) { if (n <= old) { h->size = n; RET(P(2)); } RET(0); }
    if (n > 1ull << 40 || !(h = realloc(h, n + sizeof *h))) RET(0);
    if (n > old && A32(1) & 8) memset((u8 *)(h + 1) + old, 0, n - old);
    h->size = n; RET(h + 1);
}
W(HeapQueryInformation) { if (A(3) >= 4) *(u32 *)P(2) = 2; RET(1); }
ALWAYS(GetProcessHeap, 0x10000)
W(LocalAlloc) { RET(heap_new(A(1), A32(0) & 0x40)); }
W(GlobalAlloc) { RET(heap_new(A(1), A32(0) & 0x40)); }
W(LocalReAlloc) { head *h = P(0) ? realloc((head *)P(0) - 1, A(1) + sizeof *h) : 0; if (!h) RET(0); if (A(1) > h->size && A32(2) & 0x40) memset((u8 *)(h + 1) + h->size, 0, A(1) - h->size); h->size = A(1); RET(h + 1); }
W(LocalFree) { if (P(0)) free((head *)P(0) - 1); RET(0); }
W(GlobalFree) { if (P(0)) free((head *)P(0) - 1); RET(0); }
W(CoTaskMemAlloc) { RET(heap_new(A(0), 0)); }
W(CoTaskMemFree) { if (P(0)) free((head *)P(0) - 1); RET(0); }

static struct { u64 lo, size; } regions[8192]; static int nregions; static pthread_mutex_t region_lock = PTHREAD_MUTEX_INITIALIZER;
static void hold_regions(sigset_t *old) { sigset_t s; sigfillset(&s); sigdelset(&s, SIGSEGV); sigdelset(&s, SIGBUS); pthread_sigmask(SIG_BLOCK, &s, old); pthread_mutex_lock(&region_lock); }  /* never stopped while holding it */
static void drop_regions(sigset_t *old) { pthread_mutex_unlock(&region_lock); pthread_sigmask(SIG_SETMASK, old, 0); }
W(VirtualAlloc) {
    u64 at = A(0), n = A(1) + 4095 & ~4095ull, r = 0; u32 type = A32(2); sigset_t o; if (!n) FAIL(E_PARAM, 0);
    if (at && !(type & 0x2000)) { u64 lo = at & ~4095ull, hi = at + A(1) + 4095 & ~4095ull; if (type & 0x1000 && mprotect((void *)lo, hi - lo, PROT_READ | PROT_WRITE)) FAIL(E_MEMORY, 0); RET(lo); }
    u8 *p = mmap(at ? (void *)(at & ~65535ull) : 0, n + 65536, type & 0x1000 ? PROT_READ | PROT_WRITE : PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) FAIL(E_MEMORY, 0);
    r = (u64)p + 65535 & ~65535ull; if (r > (u64)p) munmap(p, r - (u64)p); u64 end = (u64)p + n + 65536; if (end > r + n) munmap((void *)(r + n), end - r - n);
    if (at && r != (at & ~65535ull)) { munmap((void *)r, n); FAIL(487, 0); }
    hold_regions(&o); if (nregions == 8192) abort(); regions[nregions].lo = r; regions[nregions++].size = n; drop_regions(&o);
    RET(r);
}
W(VirtualFree) {
    u64 at = A(0), n = 0; sigset_t o;
    if (A32(2) & 0x4000) { u64 lo = at & ~4095ull, hi = at + A(1) + 4095 & ~4095ull; madvise((void *)lo, hi - lo, MADV_DONTNEED); RET(1); }
    hold_regions(&o); for (int i = 0; i < nregions; i++) if (regions[i].lo == at) { n = regions[i].size; regions[i] = regions[--nregions]; break; } drop_regions(&o);
    if (!n) FAIL(E_PARAM, 0); munmap((void *)at, n); RET(1);
}
W(VirtualQuery) {                                               /* the collector calls this while other threads are stopped: take no lock they could hold */
    u64 at = A(0) & ~4095ull, base = at, size = 4096;      /* as on Windows, the answer starts at the page asked about */
    u8 *m = P(1); u32 protect = 4, state = 0x1000, type = 0x20000; memset(m, 0, 48);
    if (at - (u64)IMG < img_size) base = (u64)IMG, size = img_size - (at - (u64)IMG), type = 0x1000000, protect = at - (u64)IMG < 0x5166000 ? 0x20 : 4;
    else if (at >> 39 || at < 65536) RET(0);
    else {
        base = 65536;                                           /* the C library's heap: the collector wants one base for all of it */
        int found = 0;
        for (int i = 0; i < 512 && !found; i++) { thr *t = threads[i]; if (!t) continue;
            u64 l = t->lo & ~4095ull; if (at >= l && at < t->hi) base = l, size = t->hi - at, found = 1; else if (at == l - 4096) protect = 1, found = 1; }
        sigset_t o; if (!found) { hold_regions(&o); for (int i = 0; i < nregions; i++) if (at - regions[i].lo < regions[i].size) { base = regions[i].lo; size = regions[i].size - (at - base); break; } drop_regions(&o); }
    }
    *(u64 *)m = at; *(u64 *)(m + 8) = base; *(u32 *)(m + 16) = protect; *(u64 *)(m + 24) = size; *(u32 *)(m + 32) = state; *(u32 *)(m + 36) = protect; *(u32 *)(m + 40) = type; RET(48);
}
static void sysinfo_(cpu *c) { u8 *s = P(0); memset(s, 0, 48); *(u16 *)s = 9; *(u32 *)(s + 4) = 4096; *(u64 *)(s + 8) = 65536; *(u64 *)(s + 16) = 0x7ffffeffff; u32 n = sysconf(_SC_NPROCESSORS_CONF); *(u64 *)(s + 24) = (1ull << n) - 1; *(u32 *)(s + 32) = n; *(u32 *)(s + 36) = 8664; *(u32 *)(s + 40) = 65536; *(u16 *)(s + 44) = 6; }
W(GetSystemInfo) { sysinfo_(c); } W(GetNativeSystemInfo) { sysinfo_(c); }

/* ---------------------------------------------------------------- locks */
static u32 tid(void) { static _Thread_local u32 t; if (!t) t = gettid(); return t; }
typedef struct { u64 debug; volatile u32 state, depth; u64 owner, pad, spin; } csect;       /* 40 bytes, as on Windows. state: 0 free, 1 taken, 2 taken and waited for */
static void cs_init(csect *l) { memset(l, 0, sizeof *l); l->debug = ~0ull; }
static void cs_enter(csect *l) {
    u32 t = tid(), z = 0; if (__atomic_load_n(&l->owner, __ATOMIC_RELAXED) == t) { l->depth++; return; }
    if (!__atomic_compare_exchange_n(&l->state, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        for (int i = 0; i < 100; i++) { z = 0; if (!l->state && __atomic_compare_exchange_n(&l->state, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) goto got; __asm__ volatile("yield"); }
        while (__atomic_exchange_n(&l->state, 2, __ATOMIC_ACQUIRE)) futex_wait(&l->state, 2, -1);
    }
got: __atomic_store_n(&l->owner, t, __ATOMIC_RELAXED); l->depth = 1;
}
static void cs_leave(csect *l) { if (--l->depth) return; __atomic_store_n(&l->owner, 0, __ATOMIC_RELAXED); if (__atomic_exchange_n(&l->state, 0, __ATOMIC_RELEASE) == 2) futex_wake(&l->state, 1); }
W(InitializeCriticalSection) { cs_init(P(0)); } W(InitializeCriticalSectionEx) { cs_init(P(0)); RET(1); } W(InitializeCriticalSectionAndSpinCount) { cs_init(P(0)); RET(1); }
W(EnterCriticalSection) { cs_enter(P(0)); } W(LeaveCriticalSection) { cs_leave(P(0)); } W(DeleteCriticalSection) { (void)c; }
W(TryEnterCriticalSection) { csect *l = P(0); u32 z = 0; if (l->owner == tid()) { l->depth++; RET(1); } if (!__atomic_compare_exchange_n(&l->state, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) RET(0); l->owner = tid(); l->depth = 1; RET(1); }

typedef struct { volatile u32 state, waiters; } srw;            /* state: 0 free, ~0 writer, else number of readers */
static void srw_wait(srw *l, u32 s) { __atomic_fetch_add(&l->waiters, 1, __ATOMIC_SEQ_CST); futex_wait(&l->state, s, -1); __atomic_fetch_sub(&l->waiters, 1, __ATOMIC_SEQ_CST); }
static void srw_lock(srw *l) { for (;;) { u32 s = 0; if (__atomic_compare_exchange_n(&l->state, &s, ~0u, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return; srw_wait(l, s); } }
static void srw_share(srw *l) { u32 s = l->state; for (;;) { if (s == ~0u) { srw_wait(l, s); s = l->state; } else if (__atomic_compare_exchange_n(&l->state, &s, s + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return; } }
static void srw_unlock(srw *l) { __atomic_store_n(&l->state, 0, __ATOMIC_SEQ_CST); if (__atomic_load_n(&l->waiters, __ATOMIC_SEQ_CST)) futex_wake(&l->state, 1 << 30); }
static void srw_unshare(srw *l) { if (!__atomic_sub_fetch(&l->state, 1, __ATOMIC_SEQ_CST) && __atomic_load_n(&l->waiters, __ATOMIC_SEQ_CST)) futex_wake(&l->state, 1 << 30); }
W(InitializeSRWLock) { *(u64 *)P(0) = 0; }
W(AcquireSRWLockExclusive) { srw_lock(P(0)); } W(ReleaseSRWLockExclusive) { srw_unlock(P(0)); } W(AcquireSRWLockShared) { srw_share(P(0)); } W(ReleaseSRWLockShared) { srw_unshare(P(0)); }

static void cv_wake(volatile u32 *v, int n) { __atomic_fetch_add(v, 1, __ATOMIC_SEQ_CST); futex_wake(v, n); }
W(InitializeConditionVariable) { *(u64 *)P(0) = 0; } W(WakeAllConditionVariable) { cv_wake(P(0), 1 << 30); } W(WakeConditionVariable) { cv_wake(P(0), 1); }
static int64_t wait_ms(u32 v) { return v == ~0u ? -1 : v; }
W(SleepConditionVariableCS) { volatile u32 *v = P(0); csect *l = P(1); u32 s = *v; cs_leave(l); int ok = futex_wait_r(v, s, wait_ms(A32(2))); cs_enter(l); if (!ok) FAIL(E_TIMEOUT, 0); RET(1); }
W(SleepConditionVariableSRW) { volatile u32 *v = P(0); srw *l = P(1); u32 s = *v, sh = A32(3) & 1; if (sh) srw_unshare(l); else srw_unlock(l); int ok = futex_wait_r(v, s, wait_ms(A32(2))); if (sh) srw_share(l); else srw_lock(l); if (!ok) FAIL(E_TIMEOUT, 0); RET(1); }
W(InitializeSListHead) { memset(P(0), 0, 16); }
W(InterlockedFlushSList) { u64 *h = P(0); RET(__atomic_exchange_n(&h[1], 0, __ATOMIC_ACQ_REL)); }

/* ---------------------------------------------------------------- threads */
#define PROC ((u64)-1)
#define SELF ((u64)-2)
static thr *thread_of(u64 h) { if (h == SELF) return me; thr *t = (thr *)h; return h && h != PROC && t->h.type == H_THREAD ? t : 0; }
W(CreateThread) { thr *t = start_thread(0, 0, A(2), A(3), A32(4) >> 2 & 1); if (!t) FAIL(E_MEMORY, 0); if (P(5)) *(u32 *)P(5) = t->tid; RET(t); }
W(GetCurrentThread) { RET(SELF); } W(GetCurrentThreadId) { if (*(u64 *)c->r[4] == (u64)IMG + gc_push_all_return_rva) push_host_stacks(); RET(tid()); } W(GetCurrentProcess) { RET(PROC); } W(GetCurrentProcessId) { RET(getpid()); }
W(SwitchToThread) { sched_yield(); RET(1); }
W(Sleep) { u32 n = A32(0); if (!n) sched_yield(); else { struct timespec t = { n / 1000, n % 1000 * 1000000l }; while (nanosleep(&t, &t) && errno == EINTR); } }
W(SuspendThread) {
    thr *t = thread_of(A(0)); if (!t || t == me || t->done) FAIL(E_HANDLE, ~0u);
    int before = __atomic_load_n(&t->suspend, __ATOMIC_SEQ_CST);
    for (;;) {                                                  /* let it leave an earlier stop before asking again: once it sees the new request it would stay in the old one */
        if (!before) while (__atomic_load_n(&t->stopped, __ATOMIC_SEQ_CST)) futex_wait(&t->stopped, 1, 100);
        if (__atomic_compare_exchange_n(&t->suspend, &before, before + 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) break;
    }
    if (!before && syscall(SYS_tgkill, getpid(), t->tid, SIGURG)) { __atomic_fetch_sub(&t->suspend, 1, __ATOMIC_SEQ_CST); FAIL(E_ACCESS, ~0u); }
    while (!__atomic_load_n(&t->stopped, __ATOMIC_SEQ_CST)) { futex_wait(&t->stopped, 0, 100); if (t->done) RET(~0u); }
    RET(before);
}
W(ResumeThread) {
    thr *t = thread_of(A(0)); if (!t) FAIL(E_HANDLE, ~0u);
    if (__atomic_load_n(&t->hold, __ATOMIC_SEQ_CST)) { __atomic_store_n(&t->hold, 0, __ATOMIC_SEQ_CST); futex_wake(&t->hold, 1); RET(1); }
    if (!t->suspend) RET(0);
    int before = __atomic_fetch_sub(&t->suspend, 1, __ATOMIC_SEQ_CST); futex_wake(&t->suspend, 1); RET(before);
}
W(GetThreadContext) { thr *t = thread_of(A(0)); u8 *x = P(1); if (!t) FAIL(E_HANDLE, 0); memset(x + 0x78, 0, 0x88); *(u64 *)(x + 0x98) = t->sp; *(u64 *)(x + 0xf8) = (u64)IMG + 0x1000; RET(1); }
W(DuplicateHandle) { u64 h = A(1); if (h == SELF) h = (u64)me; if (h != PROC) { if (!h) FAIL(E_HANDLE, 0); __atomic_fetch_add(&((obj *)h)->refs, 1, __ATOMIC_SEQ_CST); } *(u64 *)P(3) = h; RET(1); }
W(SetThreadPriority) {                                          /* raised threads (sound) get Android's audio priority, others stay as they are */
    thr *t = thread_of(A(0)); if (t && (int)A32(1) > 0) setpriority(PRIO_PROCESS, t->tid, A32(1) >= 15 ? -19 : -16); RET(1); }
W(GetProcessAffinityMask) { *(u64 *)P(1) = *(u64 *)P(2) = (1ull << sysconf(_SC_NPROCESSORS_CONF)) - 1; RET(1); } W(SetThreadAffinityMask) { RET((1ull << sysconf(_SC_NPROCESSORS_CONF)) - 1); } W(SetThreadErrorMode) { if (P(1)) *(u32 *)P(1) = 0; RET(1); }
W(SetThreadDescription) { char b[64]; thr *t = thread_of(A(0)); int n = to8(P(1), wlen(P(1)), b, 63); if (n < 0) n = 0; b[n < 15 ? n : 15] = 0; if (t == me) pthread_setname_np(pthread_self(), b); RET(0); }
W(GetThreadDescription) { u16 *p = heap_new(2, 1); *(u64 *)P(1) = (u64)p; RET(0); }
static volatile int nslots = 1; static u64 fls_callbacks[1088];
static u32 new_slot(u64 cb) { u32 i = __atomic_fetch_add(&nslots, 1, __ATOMIC_SEQ_CST); if (i >= 1088) abort(); fls_callbacks[i] = cb; return i; }
W(TlsAlloc) { RET(new_slot(0)); } W(FlsAlloc) { RET(new_slot(A(0))); } W(TlsFree) { RET(1); } W(FlsFree) { fls_callbacks[A32(0) % 1088] = 0; RET(1); }
W(TlsGetValue) { me->last_error = 0; RET(me->slots[A32(0) % 1088]); } W(FlsGetValue) { me->last_error = 0; RET(me->slots[A32(0) % 1088]); }
W(TlsSetValue) { me->slots[A32(0) % 1088] = A(1); RET(1); } W(FlsSetValue) { me->slots[A32(0) % 1088] = A(1); RET(1); }
void fls_thread_exit(thr *t) { for (int i = 1; i < nslots; i++) { u64 v = t->slots[i]; t->slots[i] = 0; if (v && fls_callbacks[i]) call_guest(fls_callbacks[i], v, 0, 0, 0); } }
W(GetLastError) { RET(me->last_error); } W(SetLastError) { me->last_error = A32(0); }

/* ---------------------------------------------------------------- exceptions (unwind.c does the work) */
static volatile unsigned thrown;
W(RaiseException) { if (A32(0) == 0x406D1388) return; thrown++; rt_raise(c, A32(0), A32(1), A32(2), P(3)); }
W(RtlUnwindEx) { rt_unwind_ex(c, A(0), A(1), P(2), A(3)); } W(RtlUnwind) { rt_unwind_ex(c, A(0), A(1), P(2), A(3)); }
W(RtlCaptureContext) { rt_capture(c, P(0)); } W(RtlLookupFunctionEntry) { *(u64 *)P(1) = rt_module_base(A(0)); RET(rt_lookup(A(0))); }
W(RtlVirtualUnwind) { RET(rt_virtual_unwind(A32(0), A(2), P(3), P(4), P(5), P(6))); }
W(RtlPcToFileHeader) { u64 b = A(0) - (u64)IMG < img_size ? rt_module_base(A(0)) : 0; *(u64 *)P(1) = b; RET(b); }
W(RtlCaptureStackBackTrace) { if (P(3)) *(u32 *)P(3) = 0; RET(0); }
W(SetUnhandledExceptionFilter) { RET(0); } W(UnhandledExceptionFilter) { die(c, "guest called UnhandledExceptionFilter", 0); }
W(ExitProcess) { die(c, "guest called ExitProcess", A32(0)); } W(TerminateProcess) { die(c, "guest called TerminateProcess", A32(1)); }
ALWAYS(IsDebuggerPresent, 0)
W(EncodePointer) { RET(A(0)); } W(DecodePointer) { RET(A(0)); }
W(IsProcessorFeaturePresent) { u32 f = A32(0); RET(f == 6 || f == 10 || f == 13 || f == 14); }      /* SSE, SSE2, SSE3, cmpxchg16b; not fast-fail */

/* ---------------------------------------------------------------- time */
static u64 now_ns(int k) { struct timespec t; clock_gettime(k, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static u64 filetime(struct timespec t) { return t.tv_sec * 10000000ull + t.tv_nsec / 100 + 116444736000000000ull; }
W(QueryPerformanceCounter) { *(u64 *)P(0) = now_ns(CLOCK_MONOTONIC) / 100; RET(1); } W(QueryPerformanceFrequency) { *(u64 *)P(0) = 10000000; RET(1); }
static void clock_now(cpu *c) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); *(u64 *)P(0) = filetime(t); }
W(GetSystemTimeAsFileTime) { clock_now(c); } W(GetSystemTimePreciseAsFileTime) { clock_now(c); }
W(GetTickCount64) { RET(now_ns(CLOCK_MONOTONIC) / 1000000); }
W(GetSystemTimes) { u64 t = now_ns(CLOCK_PROCESS_CPUTIME_ID) / 100, w = now_ns(CLOCK_MONOTONIC) / 100; if (P(0)) *(u64 *)P(0) = w; if (P(1)) *(u64 *)P(1) = w; if (P(2)) *(u64 *)P(2) = t; RET(1); }
static u32 zone(u8 *z, int size) {                              /* TIME_ZONE_INFORMATION: today's offset, no yearly rules */
    time_t t = time(0); struct tm l; localtime_r(&t, &l); memset(z, 0, size); *(int *)z = -(int)(l.tm_gmtoff / 60);
    const char *n = l.tm_zone ? l.tm_zone : "UTC"; for (int i = 0; n[i] && i < 31; i++) ((u16 *)(z + 4))[i] = ((u16 *)(z + 88))[i] = n[i]; return 0;
}
W(GetTimeZoneInformation) { RET(zone(P(0), 172)); } W(GetDynamicTimeZoneInformation) { RET(zone(P(0), 432)); } W(GetTimeZoneInformationForYear) { zone(P(2), 172); RET(1); }
ALWAYS(GetDynamicTimeZoneInformationEffectiveYears, 2) ALWAYS(EnumDynamicTimeZoneInformation, 259)

/* ---------------------------------------------------------------- modules and process */
#define SYSTEM_MODULE 0x7fff00000000ull                         /* stands for every Windows DLL */
W(GetModuleHandleW) { RET(P(0) ? SYSTEM_MODULE : (u64)IMG); }
W(GetModuleHandleExW) { u64 a = A(1); *(u64 *)P(2) = !(A32(0) & 4) ? (a ? SYSTEM_MODULE : (u64)IMG) : a - (u64)IMG < img_size ? rt_module_base(a) : SYSTEM_MODULE; RET(1); }
W(LoadLibraryExW) { RET(SYSTEM_MODULE); } W(FreeLibrary) { RET(1); }
W(LoadLibraryW) {                                               /* only the sound library calls this, for its effects and for the controller */
    char b[300]; int n = to8(P(0), wlen(P(0)), b, 299); b[n < 0 ? 0 : n] = 0; char *f = b; for (char *q = b; *q; q++) if (*q == '/' || *q == '\\') f = q + 1; char *dot = strrchr(f, '.'); if (dot) *dot = 0;
    if (!strncasecmp(f, "XInput", 6)) RET(SYSTEM_MODULE);       /* rumble_android.c */
    u64 h = module_open(f); fprintf(stderr, "sound library asks for %s: %s\n", f, h ? "translated" : "absent"); if (!h) FAIL(126, 0); RET(h);
}
W(GetProcAddress) {
    const char *n = P(1); if (A(0) != (u64)IMG && A(0) - (u64)IMG < img_size) { u64 e = A(1) >> 16 ? module_find(A(0), n) : 0; if (!e) FAIL(E_PROC, 0); RET(e); }
    u64 a = A(1) >> 16 ? shim_find(n) : 0; if (A(0) == (u64)IMG && A(1) >> 16) for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, n)) a = (u64)IMG + e->rva;
    if (!a) { if (verbose) fprintf(stderr, "note: GetProcAddress has no %s\n", A(1) >> 16 ? n : "ordinal"); FAIL(E_PROC, 0); } RET(a);
}
static int guest_path(const char *s, u16 *d, int cap) {        /* /a/b -> C:\a\b; returns the length without the terminator, or the size needed */
    char b[1100]; snprintf(b, sizeof b, "%s%s", *s == '/' ? "C:" : "", s); for (char *p = b; *p; p++) if (*p == '/') *p = '\\';
    int n = to16((u8 *)b, strlen(b) + 1, 0, 0, 0); if (n > cap) return n; to16((u8 *)b, strlen(b) + 1, d, cap, 0); return n - 1;
}
W(GetModuleFileNameW) { char b[600]; snprintf(b, sizeof b, "%s/%s", game_dir, P(0) == IMG ? "GameAssembly.dll" : "Cairn.exe"); int n = guest_path(b, P(1), A32(2)); if (n >= (int)A32(2)) FAIL(E_BUFFER, A32(2)); RET(n); }
W(GetModuleFileNameA) { snprintf(P(1), A32(2), "C:\\Cairn.exe"); RET(strlen(P(1))); }
static u16 cmdw[] = u"Cairn.exe"; static char cmda[] = "Cairn.exe";
W(GetCommandLineW) { RET(cmdw); } W(GetCommandLineA) { RET(cmda); }
W(GetStartupInfoW) { memset(P(0), 0, 104); *(u32 *)P(0) = 104; }
W(GetVersionExW) { u32 *v = P(0); v[1] = 10; v[2] = 0; v[3] = 19045; v[4] = 2; ((u16 *)v)[10] = 0; RET(1); }
W(GetComputerNameW) { u32 *n = P(1); if (!put16("Android", P(0), *n)) { *n = 8; FAIL(111, 0); } *n = 7; RET(1); }
W(GetUserNameW) { u32 *n = P(1); if (!put16("player", P(0), *n)) { *n = 7; RET(0); } *n = 7; RET(1); }
static u16 envblock[2] = { 0, 0 };
W(GetEnvironmentStringsW) { RET(envblock); } W(FreeEnvironmentStringsW) { RET(1); }
W(GetEnvironmentVariableW) { char n[256], *v; int k = to8(P(0), wlen(P(0)) + 1, n, 256); if (k < 0 || !(v = getenv(n))) FAIL(E_ENV, 0); k = to16((u8 *)v, strlen(v) + 1, 0, 0, 0); if (k > (int)A32(2)) RET(k); to16((u8 *)v, strlen(v) + 1, P(1), k, 0); RET(k - 1); }
W(SetEnvironmentVariableW) { char n[256], v[4096]; if (to8(P(0), wlen(P(0)) + 1, n, 256) < 0) FAIL(E_PARAM, 0); if (!P(1)) unsetenv(n); else if (to8(P(1), wlen(P(1)) + 1, v, 4096) < 0 || setenv(n, v, 1)) FAIL(E_PARAM, 0); RET(1); }
W(FormatMessageW) { char b[64]; if (A32(0) & 0x100) { u16 *p = heap_new(128, 1); *(u64 *)P(4) = (u64)p; snprintf(b, sizeof b, "Error %u", A32(2)); RET(put16(b, p, 64) - 1); } snprintf(b, sizeof b, "Error %u", A32(2)); int n = put16(b, P(4), A32(5)); RET(n ? n - 1 : 0); }
W(MessageBoxA) { fprintf(stderr, "message box: %s: %s\n", (char *)P(2), (char *)P(1)); RET(1); }
W(BCryptGenRandom) { u8 *p = P(1); for (u32 n = A32(2); n;) { ssize_t k = getrandom(p, n < 256 ? n : 256, 0); if (k > 0) p += k, n -= k; } RET(0); }

/* ---------------------------------------------------------------- files */
typedef struct { obj h; int fd, writable; DIR *d; } file;
typedef struct { obj h; DIR *d; char dir[1100], pattern[256]; } find;
static file std[3] = { { { H_FILE, 1 << 20 }, 0 }, { { H_FILE, 1 << 20 }, 1, 1 }, { { H_FILE, 1 << 20 }, 2, 1 } };
static file *file_of(u64 h) { file *f = (file *)h; return h && h != PROC && h != SELF && (f->h.type == H_FILE || f->h.type == H_MAP) ? f : 0; }
int host_path(const u16 *w, char *o) {                   /* C:\a\b, \\?\C:\a\b or relative -> host path */
    int n = to8(w, wlen(w) + 1, o, 1024); if (n < 0) { set_error(206); return 0; }
    char *p = o; for (char *q = o; *q; q++) if (*q == '\\') *q = '/';
    if (!strncmp(p, "//?/", 4)) p += 4; if (isalpha(*p) && p[1] == ':') p += 2;
    memmove(o, p, strlen(p) + 1); if (!*o) strcpy(o, "/"); n = strlen(o); while (n > 1 && o[n - 1] == '/') o[--n] = 0; return 1;
}
static u32 attributes(const struct stat *s) { return (S_ISDIR(s->st_mode) ? 0x10 : 0x80) | (s->st_mode & 0222 ? 0 : 1); }
W(CreateFileW) {
    char p[1100]; if (!host_path(P(0), p)) RET(PROC);
    u32 a = A32(1), d = A32(4); int w = a & 0x50000000 || a & 6, r = a & 0x90000000 || a & 1, fl = (w ? (r ? O_RDWR : O_WRONLY) : O_RDONLY) | O_CLOEXEC; struct stat s; int there = !stat(p, &s);
    if (d == 1) fl |= O_CREAT | O_EXCL; if (d == 2) fl |= O_CREAT | O_TRUNC; if (d == 4) fl |= O_CREAT; if (d == 5) fl |= O_TRUNC;
    int fd = open(p, fl, 0660); if (fd < 0) FAIL(d == 1 && errno == EEXIST ? 80 : from_errno(), PROC);
    file *f = calloc(1, sizeof *f); f->h.type = H_FILE; f->h.refs = 1; f->fd = fd; f->writable = w; set_error(there && (d == 2 || d == 4) ? E_EXISTS : 0); RET(f);
}
W(GetFileAttributesW) { char p[1100]; struct stat s; if (!host_path(P(0), p) || stat(p, &s)) FAIL(from_errno(), ~0u); RET(attributes(&s)); }
W(GetFileSize) { file *f = file_of(A(0)); struct stat s; if (!f || fstat(f->fd, &s)) FAIL(E_HANDLE, ~0u); if (P(1)) *(u32 *)P(1) = s.st_size >> 32; set_error(0); RET((u32)s.st_size); }
/* "Overlapped" transfers with a completion routine: done at once, the routine runs when this thread next waits alertably (sync_android.c) */
static void transfer(cpu *c, int out) {
    file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, 0); u8 *b = P(1); u64 k = 0, n = A32(2), *ov = P(3); off64_t at = ov[2];
    while (k < n) { ssize_t g = out ? pwrite64(f->fd, b + k, n - k, at + k) : pread64(f->fd, b + k, n - k, at + k); if (g < 0) { if (errno == EINTR) continue; FAIL(from_errno(), 0); } if (!g) break; k += g; }
    if (!k && n) FAIL(38, 0); ov[0] = 0; ov[1] = k; apc_queue(A(4), 0, k, (u64)ov); set_error(0); RET(1);
}
W(ReadFileEx) { transfer(c, 0); } W(WriteFileEx) { transfer(c, 1); }
W(CloseHandle) {
    u64 h = A(0); if (h == PROC || h == SELF) RET(1); obj *o = (obj *)h; if (!o) FAIL(E_HANDLE, 0);
    if (!__atomic_sub_fetch(&o->refs, 1, __ATOMIC_SEQ_CST)) { if (o->type == H_FILE || o->type == H_MAP) { if (((file *)o)->d) closedir(((file *)o)->d); close(((file *)o)->fd); } o->type = 0; free(o); } RET(1);
}
static void at_offset(file *f, u64 ov) { if (ov) lseek64(f->fd, *(u64 *)(ov + 16), SEEK_SET); }
W(ReadFile) { file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, 0); at_offset(f, A(4)); u64 k = 0, n = A32(2); while (k < n) { ssize_t g = read(f->fd, (u8 *)P(1) + k, n - k); if (g < 0) { if (errno == EINTR) continue; FAIL(from_errno(), 0); } if (!g) break; k += g; } if (P(3)) *(u32 *)P(3) = k; if (A(4)) { *(u64 *)(A(4) + 8) = k; if (!k && n) FAIL(38, 0); } RET(1); }
W(WriteFile) { file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, 0); at_offset(f, A(4)); u64 k = 0, n = A32(2); while (k < n) { ssize_t g = write(f->fd, (u8 *)P(1) + k, n - k); if (g < 0) { if (errno == EINTR) continue; FAIL(from_errno(), 0); } k += g; } if (P(3)) *(u32 *)P(3) = k; if (A(4)) *(u64 *)(A(4) + 8) = k; RET(1); }
W(WriteConsoleW) { char b[4096]; int n = A32(2) > 1000 ? 1000 : A32(2), k = to8(P(1), n, b, 4096); if (k > 0) write(2, b, k); if (P(3)) *(u32 *)P(3) = n; RET(1); }
W(SetFilePointerEx) { file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, 0); off64_t r = lseek64(f->fd, (int64_t)A(1), A32(3)); if (r < 0) FAIL(from_errno(), 0); if (P(2)) *(u64 *)P(2) = r; RET(1); }
W(SetFilePointer) { file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, ~0u); int *hi = P(2); int64_t d = hi ? (int64_t)*hi << 32 | A32(1) : (int32_t)A32(1); off64_t r = lseek64(f->fd, d, A32(3)); if (r < 0) FAIL(from_errno(), ~0u); if (hi) *hi = r >> 32; set_error(0); RET((u32)r); }
W(SetEndOfFile) { file *f = file_of(A(0)); if (!f || ftruncate64(f->fd, lseek64(f->fd, 0, SEEK_CUR))) FAIL(from_errno(), 0); RET(1); }
W(FlushFileBuffers) { file *f = file_of(A(0)); if (f) fsync(f->fd); RET(1); }
W(GetFileSizeEx) { file *f = file_of(A(0)); struct stat s; if (!f || fstat(f->fd, &s)) FAIL(E_HANDLE, 0); *(u64 *)P(1) = s.st_size; RET(1); }
W(GetFileType) { file *f = file_of(A(0)); struct stat s; if (!f || fstat(f->fd, &s)) FAIL(E_HANDLE, 0); RET(S_ISREG(s.st_mode) || S_ISDIR(s.st_mode) ? 1 : S_ISCHR(s.st_mode) ? 2 : 3); }
W(GetStdHandle) { int k = -10 - (int)A32(0); RET(k >= 0 && k < 3 ? (u64)&std[k] : 0); } W(SetStdHandle) { RET(1); }
W(GetConsoleMode) { FAIL(E_HANDLE, 0); } W(ReadConsoleW) { FAIL(E_HANDLE, 0); }
W(GetFileInformationByHandleEx) {
    file *f = file_of(A(0)); struct stat s; u8 *o = P(2); if (!f || fstat(f->fd, &s)) FAIL(E_HANDLE, 0); memset(o, 0, A32(3));
    if (A32(1) == 0) { *(u64 *)o = *(u64 *)(o + 16) = *(u64 *)(o + 24) = filetime(s.st_mtim); *(u64 *)(o + 8) = filetime(s.st_atim); *(u32 *)(o + 32) = attributes(&s); RET(1); }
    if (A32(1) == 1) { *(u64 *)o = s.st_blocks * 512ull; *(u64 *)(o + 8) = s.st_size; *(u32 *)(o + 16) = s.st_nlink; o[21] = S_ISDIR(s.st_mode); RET(1); }
    if (A32(1) == 18) { *(u64 *)o = s.st_dev; *(u64 *)(o + 8) = s.st_ino; RET(1); }
    fprintf(stderr, "note: file information class %u not written\n", A32(1)); FAIL(E_PARAM, 0);
}
W(SetFileInformationByHandle) {
    file *f = file_of(A(0)); u8 *i = P(2); if (!f) FAIL(E_HANDLE, 0);
    if (A32(1) == 0) { struct timespec t[2]; u64 v[2] = { *(u64 *)(i + 8), *(u64 *)(i + 16) }; for (int k = 0; k < 2; k++) { if (!v[k] || v[k] == ~0ull) t[k].tv_nsec = UTIME_OMIT; else { v[k] -= 116444736000000000ull; t[k].tv_sec = v[k] / 10000000; t[k].tv_nsec = v[k] % 10000000 * 100; } } futimens(f->fd, t); RET(1); }
    if (A32(1) == 6) { if (ftruncate64(f->fd, *(u64 *)i)) FAIL(from_errno(), 0); RET(1); }
    if (A32(1) == 5) RET(1);
    FAIL(E_SUPPORT, 0);
}
W(GetFileAttributesExW) { char p[1100]; struct stat s; u32 *o = P(2); if (!host_path(P(0), p) || stat(p, &s)) FAIL(from_errno(), 0); o[0] = attributes(&s); u64 t = filetime(s.st_mtim); memcpy(o + 1, &t, 8); memcpy(o + 3, &t, 8); memcpy(o + 5, &t, 8); o[7] = (u64)s.st_size >> 32; o[8] = s.st_size; RET(1); }
W(SetFileAttributesW) { char p[1100]; struct stat s; if (!host_path(P(0), p) || stat(p, &s)) FAIL(from_errno(), 0); chmod(p, A32(1) & 1 ? s.st_mode & ~0222 : s.st_mode | 0200); RET(1); }
W(CreateDirectoryW) { char p[1100]; if (!host_path(P(0), p) || mkdir(p, 0770)) FAIL(from_errno(), 0); RET(1); }
W(RemoveDirectoryW) { char p[1100]; if (!host_path(P(0), p) || rmdir(p)) FAIL(from_errno(), 0); RET(1); }
W(DeleteFileW) { char p[1100]; if (!host_path(P(0), p) || unlink(p)) FAIL(from_errno(), 0); RET(1); }
W(MoveFileExW) { char p[1100], q[1100]; struct stat s; if (!host_path(P(0), p) || !host_path(P(1), q)) RET(0); if (!(A32(2) & 1) && !stat(q, &s)) FAIL(E_EXISTS, 0); if (rename(p, q)) FAIL(from_errno(), 0); RET(1); }
W(ReplaceFileW) { char p[1100], q[1100], b[1100]; if (!host_path(P(0), p) || !host_path(P(1), q)) RET(0); if (P(2) && host_path(P(2), b)) rename(p, b); if (rename(q, p)) FAIL(from_errno(), 0); RET(1); }
static int copy(const char *p, const char *q, int excl) {
    int a = open(p, O_RDONLY | O_CLOEXEC), b = a < 0 ? -1 : open(q, O_WRONLY | O_CREAT | O_CLOEXEC | (excl ? O_EXCL : O_TRUNC), 0660), ok = b >= 0; static _Thread_local char m[65536]; ssize_t n;
    if (!ok) set_error(from_errno()); while (ok && (n = read(a, m, sizeof m)) > 0) if (write(b, m, n) != n) { set_error(from_errno()); ok = 0; }
    if (a >= 0) close(a); if (b >= 0) close(b); return ok;
}
W(CopyFileExW) { char p[1100], q[1100]; RET(host_path(P(0), p) && host_path(P(1), q) && copy(p, q, A32(5) & 1)); }
W(CopyFile2) { char p[1100], q[1100]; int excl = P(2) && ((u32 *)P(2))[1] & 1; RET(host_path(P(0), p) && host_path(P(1), q) && copy(p, q, excl) ? 0 : 0x80070000 | me->last_error); }
static int match(const char *p, const char *s) { if (!*p) return !*s; if (*p == '*') return match(p + 1, s) || (*s && match(p, s + 1)); if (!strcmp(p, ".*")) return !*s || *s == '.' ? match(p + 1, s + (*s == '.')) : 0; return *s && (*p == '?' || tolower(*p) == tolower(*s)) && match(p + 1, s + 1); }
static int next(find *f, u8 *o) {
    struct dirent *e; char p[1400]; struct stat s;
    while ((e = readdir(f->d))) {
        if (!match(f->pattern, e->d_name)) continue; snprintf(p, sizeof p, "%s/%s", f->dir, e->d_name); if (stat(p, &s)) continue;
        memset(o, 0, 592); *(u32 *)o = attributes(&s); u64 t = filetime(s.st_mtim); memcpy(o + 4, &t, 8); memcpy(o + 12, &t, 8); memcpy(o + 20, &t, 8); *(u32 *)(o + 28) = (u64)s.st_size >> 32; *(u32 *)(o + 32) = s.st_size; to16((u8 *)e->d_name, strlen(e->d_name) + 1, (u16 *)(o + 44), 260, 0); return 1;
    }
    set_error(E_NOMORE); return 0;
}
W(FindFirstFileExW) {
    char p[1100]; if (!host_path(P(0), p)) RET(PROC); find *f = calloc(1, sizeof *f); f->h.type = H_FIND; f->h.refs = 1; char *n = strrchr(p, '/');
    snprintf(f->pattern, sizeof f->pattern, "%s", n ? n + 1 : p); if (n) *n = 0; snprintf(f->dir, sizeof f->dir, "%s", n ? *p ? p : "/" : "."); if (!strcmp(f->pattern, "*.*")) strcpy(f->pattern, "*");
    if (!(f->d = opendir(f->dir))) { set_error(errno == ENOENT ? E_PATH : from_errno()); free(f); RET(PROC); } if (!next(f, P(2))) { closedir(f->d); free(f); FAIL(E_NOTFOUND, PROC); } RET(f);
}
W(FindNextFileW) { RET(next(P(0), P(1))); } W(FindClose) { find *f = P(0); closedir(f->d); free(f); RET(1); }
/* What .NET lists folders with. Only the two layouts it uses: 1 = FileDirectoryInformation, 2 = FileFullDirectoryInformation */
W(NtQueryDirectoryFile) {
    file *f = file_of(A(0)); u64 *io = P(4); u8 *o = P(5); u32 cap = A32(6), kind = A32(7), head = kind == 2 ? 68 : 64, used = 0, last = 0; int one = A32(8) & 0xff, any = 0;
    if (!f || (kind != 1 && kind != 2)) RET(f ? 0xC0000003 : 0xC0000008);
    if (!f->d) { int fd = openat(f->fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC); if (fd < 0) RET(0xC000000D); f->d = fdopendir(fd); any = 2; } else if (A32(10) & 0xff) { rewinddir(f->d); any = 2; }
    char pat[600] = "*"; if (A(9)) { u16 n = *(u16 *)P(9); const u16 *w = *(const u16 **)(A(9) + 8); int k = n ? to8(w, n / 2, pat, 599) : 1; pat[k < 0 ? 0 : k] = 0; }
    int got = 0;
    for (;;) {
        long at = telldir(f->d); struct dirent *e = readdir(f->d); struct stat st; if (!e) break;
        if (!match(pat, e->d_name) || fstatat(dirfd(f->d), e->d_name, &st, 0)) continue;
        u32 start = used + 7 & ~7u, n = 2 * to16((u8 *)e->d_name, strlen(e->d_name), 0, 0, 0);
        if (start + head + n > cap) { seekdir(f->d, at); if (!got) RET(0x80000005); break; }
        u8 *q = o + start; memset(q, 0, head); if (got) *(u32 *)(o + last) = start - last; u64 t = filetime(st.st_mtim); for (int k = 8; k < 40; k += 8) *(u64 *)(q + k) = t;
        *(u64 *)(q + 40) = st.st_size; *(u64 *)(q + 48) = st.st_blocks * 512ull; *(u32 *)(q + 56) = attributes(&st); *(u32 *)(q + 60) = n; to16((u8 *)e->d_name, strlen(e->d_name), (u16 *)(q + head), n / 2, 0);
        last = start; used = start + head + n; got++; if (one) break;
    }
    if (!got) RET(any ? 0xC000000F : 0x80000006); if (io) { io[0] = 0; io[1] = used; } RET(0);
}
ALWAYS(RegOpenKeyExW, 2) ALWAYS(RegQueryValueExW, 2) ALWAYS(RegQueryInfoKeyW, 2) ALWAYS(RegEnumKeyExW, 259) ALWAYS(RegCloseKey, 0)      /* an empty registry */
W(RtlNtStatusToDosError) { u32 v = A32(0); RET(!v ? 0 : v == 0x80000006 ? E_NOMORE : v == 0xC000000F || v == 0xC0000034 ? E_NOTFOUND : v == 0xC0000008 ? E_HANDLE : v == 0xC0000022 ? E_ACCESS : v == 0x80000005 ? 234 : E_PARAM); }
W(GetFullPathNameW) {
    char p[1100], b[2200], *part[256]; const u16 *w = P(0); if (!host_path(w, p)) RET(0); if (*p == '/') snprintf(b, sizeof b, "%s", p); else snprintf(b, sizeof b, "%s/%s", game_dir, p);
    int n = 0; for (char *save, *q = strtok_r(b, "/", &save); q; q = strtok_r(0, "/", &save)) { if (!strcmp(q, ".")) continue; if (!strcmp(q, "..")) { if (n) n--; continue; } if (n < 256) part[n++] = q; }
    char o[2300] = ""; int k = 0; for (int i = 0; i < n; i++) k += snprintf(o + k, sizeof o - k, "/%s", part[i]); int e = wlen(w); if (!k || (e && (w[e - 1] == '\\' || w[e - 1] == '/'))) strcat(o, "/");
    int r = guest_path(o, P(2), A32(1)); if (P(3)) { u64 f = 0; if (r < (int)A32(1)) for (int i = r; i > 0; i--) if (((u16 *)P(2))[i - 1] == '\\') { f = i < r ? A(2) + 2 * i : 0; break; } *(u64 *)P(3) = f; } RET(r);
}
W(GetLongPathNameW) { int n = wlen(P(0)); if (n >= (int)A32(2)) RET(n + 1); memmove(P(1), P(0), 2 * n + 2); RET(n); }
W(GetCurrentDirectoryW) { RET(guest_path(game_dir, P(1), A32(0))); }
W(GetTempPathW) { char b[600]; snprintf(b, sizeof b, "%s/tmp/", game_dir); mkdir(b, 0770); RET(guest_path(b, P(1), A32(0))); }
ALWAYS(GetLogicalDrives, 4)
static u32 folder(u16 *d) { char b[600]; const char *e = getenv("CAIRN_USER"); snprintf(b, sizeof b, "%s/%s", game_dir, e ? e : "user"); mkdir(b, 0770); return guest_path(b, d, 260) < 260 ? 0 : 0x80004005; }
W(SHGetFolderPathW) { RET(folder(P(4))); } W(SHGetKnownFolderPath) { u16 *p = heap_new(520, 1); *(u64 *)P(3) = (u64)p; RET(folder(p)); }
W(CreateFileMappingW) { file *f = file_of(A(0)); if (!f) FAIL(E_HANDLE, 0); struct stat s; fstat(f->fd, &s); u64 want = A(3) << 32 | A32(4); if (!want && !s.st_size) FAIL(1006, 0); if (want > (u64)s.st_size && f->writable) ftruncate64(f->fd, want); file *m = calloc(1, sizeof *m); m->h.type = H_MAP; m->h.refs = 1; m->fd = dup(f->fd); m->writable = f->writable; RET(m); }
W(MapViewOfFile) {
    file *f = file_of(A(0)); struct stat s; if (!f || fstat(f->fd, &s)) FAIL(E_HANDLE, 0); u64 off = A(2) << 32 | A32(3), n = A(4) ? A(4) : s.st_size - off; int w = A32(1) & 2;
    void *p = mmap(0, n, PROT_READ | (w ? PROT_WRITE : 0), w ? MAP_SHARED : MAP_PRIVATE, f->fd, off); if (p == MAP_FAILED) FAIL(from_errno(), 0);
    sigset_t o; hold_regions(&o); regions[nregions].lo = (u64)p; regions[nregions++].size = n; drop_regions(&o); RET(p);
}
W(UnmapViewOfFile) { u64 at = A(0), n = 0; sigset_t o; hold_regions(&o); for (int i = 0; i < nregions; i++) if (regions[i].lo == at) { n = regions[i].size; regions[i] = regions[--nregions]; break; } drop_regions(&o); if (!n) FAIL(E_PARAM, 0); munmap((void *)at, n); RET(1); }

/* ---------------------------------------------------------------- COM, tracing, symbols: absent */
ALWAYS(CoInitializeEx, 0) W(CoUninitialize) { (void)c; } W(CoGetApartmentType) { *(u32 *)P(0) = 1; *(u32 *)P(1) = 0; RET(0); }
ALWAYS(RoSetErrorReportingFlags, 0) W(GetRestrictedErrorInfo) { *(u64 *)P(0) = 0; RET(1); } W(RoGetActivationFactory) { *(u64 *)P(2) = 0; RET(0x80040154); }
W(WindowsCreateStringReference) { u64 *h = P(2); h[0] = A(0); *(u32 *)&h[1] = A32(1); *(u64 *)P(3) = (u64)h; RET(0); } ALWAYS(WindowsDeleteString, 0)
ALWAYS(EventRegister, 0) ALWAYS(EventUnregister, 0) ALWAYS(EventSetInformation, 0) ALWAYS(EventWrite, 0) ALWAYS(EventWriteEx, 0) ALWAYS(EventWriteString, 0) ALWAYS(EventWriteTransfer, 0) ALWAYS(EventActivityIdControl, 0) ALWAYS(EnumerateTraceGuidsEx, 50)
ALWAYS(SymInitialize, 0) ALWAYS(SymFromAddr, 0)

/* ---------------------------------------------------------------- network: this computer is offline */
enum { E_NETDOWN = 10050, HOST_NOT_FOUND_ = 11001 };
WX(WSAStartup, "WS2_32.dll#115") { memset(P(1), 0, 408); *(u32 *)P(1) = 0x02020202; RET(0); } WX(WSACleanup, "WS2_32.dll#116") { RET(0); } WX(WSAGetLastError, "WS2_32.dll#111") { RET(E_NETDOWN); }
WX(ws_htonl, "WS2_32.dll#8") { RET(htonl(A32(0))); } WX(ws_htons, "WS2_32.dll#9") { RET(htons(A(0) & 0xffff)); } WX(ws_ntohl, "WS2_32.dll#14") { RET(ntohl(A32(0))); } WX(ws_ntohs, "WS2_32.dll#15") { RET(ntohs(A(0) & 0xffff)); }
#define OFFLINE(id, n, v) WX(ws_##id, n) { FAIL(E_NETDOWN, v); }
#define SOCK(id, n, v) WX(ws_##id, n) { RET(v); }                /* sockets can be made and written to, which some start-up code insists on; nothing leaves the device */
SOCK(socket, "WS2_32.dll#23", 0x5000) SOCK(close, "WS2_32.dll#3", 0) SOCK(bind, "WS2_32.dll#2", 0) SOCK(setopt, "WS2_32.dll#21", 0) SOCK(ioctl, "WS2_32.dll#10", 0) SOCK(shutdown, "WS2_32.dll#22", 0) SOCK(send, "WS2_32.dll#19", A32(2)) SOCK(sendto, "WS2_32.dll#20", A32(2)) SOCK(select, "WS2_32.dll#18", 0)
WX(ws_getopt, "WS2_32.dll#7") { if (P(3) && P(4)) memset(P(3), 0, *(u32 *)P(4)); RET(0); }
OFFLINE(accept, "WS2_32.dll#1", ~0ull) OFFLINE(connect, "WS2_32.dll#4", ~0u) OFFLINE(peer, "WS2_32.dll#5", ~0u) OFFLINE(name, "WS2_32.dll#6", ~0u) OFFLINE(listen, "WS2_32.dll#13", ~0u) OFFLINE(recv, "WS2_32.dll#16", ~0u) OFFLINE(recvfrom, "WS2_32.dll#17", ~0u)
OFFLINE(byaddr, "WS2_32.dll#51", 0) OFFLINE(byname, "WS2_32.dll#52", 0) OFFLINE(isset, "WS2_32.dll#151", 0)
OFFLINE(wioctl, "WSAIoctl", ~0u) OFFLINE(wsend, "WSASend", ~0u) OFFLINE(wrecv, "WSARecv", ~0u) OFFLINE(wpoll, "WSAPoll", ~0u)
WX(ws_addr, "WS2_32.dll#11") { RET(inet_addr(P(0))); } WX(ws_ntoa, "WS2_32.dll#12") { struct in_addr a = { A32(0) }; RET(inet_ntoa(a)); } WX(ws_hostname, "WS2_32.dll#57") { snprintf(P(0), A32(1), "localhost"); RET(0); }
W(inet_pton) { RET(inet_pton(A32(0) == 23 ? AF_INET6 : AF_INET, P(1), P(2))); } W(inet_ntop) { RET(inet_ntop(A32(0) == 23 ? AF_INET6 : AF_INET, P(1), P(2), A32(3))); }
W(getaddrinfo) { *(u64 *)P(3) = 0; RET(HOST_NOT_FOUND_); } W(freeaddrinfo) { (void)c; } W(getnameinfo) { RET(HOST_NOT_FOUND_); }
ALWAYS(GetNetworkParams, 232) ALWAYS(GetAdaptersAddresses, 232) ALWAYS(GetIfEntry, 50)

/* ---------------------------------------------------------------- baselib: Unity's own small system library */
WX(bl_wait, "?Baselib_SystemFutex_Wait@il2cpp_baselib@@YAXPEAHHI@Z") { futex_wait(P(0), A32(1), wait_ms(A32(2))); }
WX(bl_notify, "?Baselib_SystemFutex_Notify@il2cpp_baselib@@YAXPEAHIW4Baselib_WakeupFallbackStrategy@1@@Z") { futex_wake(P(0), A32(1) > 1 << 30 ? 1 << 30 : (int)A32(1)); }
WX(bl_yield, "?Baselib_Thread_YieldExecution@il2cpp_baselib@@YAXXZ") { sched_yield(); }
WX(bl_ticks, "?Baselib_Timer_GetHighPrecisionTimerTicks@il2cpp_baselib@@YA_KXZ") { RET(now_ns(CLOCK_MONOTONIC) / 100); }
WX(bl_tid, "?Baselib_Thread_GetCurrentThreadId@il2cpp_baselib@@YA_JXZ") { RET(tid()); }

/* Native libraries that C# imports functions from. Windows' own: only what is written above. The game's plugins: absent so far. */
#define ERR(p, code) do { u32 *e = P(p); if (e && !e[10]) e[10] = (code); } while (0)          /* Baselib_ErrorState.code is at 0x28 */
static u64 find_library(const u16 *w) {
    char b[300]; int n = to8(w, wlen(w), b, 299); b[n < 0 ? 0 : n] = 0; for (char *q = b; *q; q++) *q = tolower(*q); char *f = b; for (char *q = b; *q; q++) if (*q == '/' || *q == '\\') f = q + 1; char *dot = strstr(f, ".dll"); if (dot) *dot = 0;
    static const char *const known[] = { "kernel32", "kernelbase", "user32", "ntdll", "advapi32", "shell32", "ole32", "oleaut32", "psapi", "version", "winmm", "ws2_32", "iphlpapi", "bcrypt", "crypt32", "secur32", "dbghelp", 0 };
    u64 h = plugin_open(f); for (int i = 0; known[i]; i++) if (!strcmp(f, known[i])) h = SYSTEM_MODULE;
    fprintf(stderr, "C# asks for library %s: %s\n", b, h == SYSTEM_MODULE ? "Windows itself" : h ? "stand-in" : "absent"); return h;
}
WX(bl_open, "?Baselib_DynamicLibrary_OpenUtf16@il2cpp_baselib@@YA?AUBaselib_DynamicLibrary_Handle@1@PEBGPEAUBaselib_ErrorState@1@@Z") { u64 h = find_library(P(0)); if (h) RET(h); ERR(1, 0x04000000); RET(~0ull); }
WX(bl_native, "?Baselib_DynamicLibrary_FromNativeHandle@il2cpp_baselib@@YA?AUBaselib_DynamicLibrary_Handle@1@_KIPEAUBaselib_ErrorState@1@@Z") { RET(A(0)); }
WX(bl_func, "?Baselib_DynamicLibrary_GetFunction@il2cpp_baselib@@YAPEAXUBaselib_DynamicLibrary_Handle@1@PEBDPEAUBaselib_ErrorState@1@@Z") { u64 a = A(0) == SYSTEM_MODULE ? shim_find(P(1)) : plugin_find(A(0), P(1)); if (!a) fprintf(stderr, "C# asks for function %s: absent\n", (char *)P(1)); if (!a) ERR(2, 0x04000001); RET(a); }
WX(bl_close, "?Baselib_DynamicLibrary_Close@il2cpp_baselib@@YAXUBaselib_DynamicLibrary_Handle@1@@Z") { (void)c; }
WX(bl_explain, "?Baselib_ErrorState_Explain@il2cpp_baselib@@YAIPEBUBaselib_ErrorState@1@QEADIW4Baselib_ErrorState_ExplainVerbosity@1@@Z") { char b[80]; int n = snprintf(b, sizeof b, "not available (%x)", ((u32 *)P(0))[10]); if (P(1)) snprintf(P(1), A32(2), "%s", b); RET(n + 1); }
