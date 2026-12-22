/* Exercises the translated IL2CPP runtime through its public exports. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t (*call_t)(const char *, uint64_t, uint64_t, uint64_t, uint64_t);
#define E(n, ...) E_(n, __VA_ARGS__, 0, 0, 0, 0)
#define E_(n, a, b, c, d, ...) call(n, (uint64_t)(a), (uint64_t)(b), (uint64_t)(c), (uint64_t)(d))

static call_t call;
static int failed; static uint64_t last_exception;
static void check(const char *what, int ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", what); fflush(stdout); failed += !ok; }

static uint64_t image(const char *want) {
    uint64_t n = 0, *as = (uint64_t *)E("il2cpp_domain_get_assemblies", E("il2cpp_domain_get", 0), &n);
    for (uint64_t i = 0; i < n; i++) {
        uint64_t im = E("il2cpp_assembly_get_image", as[i]);
        if (!strcmp((char *)E("il2cpp_image_get_name", im), want)) return im;
    }
    return 0;
}
static uint64_t method(uint64_t im, const char *ns, const char *cls, const char *name, int args) {
    uint64_t k = im ? E("il2cpp_class_from_name", im, ns, cls) : 0;
    return k ? E("il2cpp_class_get_method_from_name", k, name, args) : 0;
}
static uint64_t invoke(uint64_t m, uint64_t self, void **args) {
    uint64_t exc = 0, r = E("il2cpp_runtime_invoke", m, self, args, &exc);
    last_exception = exc;
    if (exc) printf("      managed exception: %s\n", (char *)E("il2cpp_class_get_name", E("il2cpp_object_get_class", exc)));
    return exc ? 0 : r;
}
static void ascii(uint64_t s, char *out, int cap) {
    int n = s ? (int)E("il2cpp_string_length", s) : 0; uint16_t *w = s ? (uint16_t *)E("il2cpp_string_chars", s) : 0;
    if (n > cap - 1) n = cap - 1;
    for (int i = 0; i < n; i++) out[i] = w[i] < 127 ? (char)w[i] : '?';
    out[n] = 0;
}

/* Garbage collection: a string that only a GC handle keeps alive must survive collections while lots of garbage is made. */
static void gc_test(uint64_t cor) {
    char buf[256], want[64]; uint64_t handles[64];
    for (int i = 0; i < 64; i++) { snprintf(want, sizeof want, "keep me %d", i * 7919); handles[i] = E("il2cpp_gchandle_new", E("il2cpp_string_new", want), 0); }
    E("il2cpp_gc_collect", 2);
    uint64_t base = E("il2cpp_gc_get_used_size", 0), top = 0, made = 0;
    for (int r = 0; r < 40; r++) {
        for (int i = 0; i < 15000; i++, made += 162) E("il2cpp_string_new", "garbage garbage garbage garbage garbage garbage garbage garbage garbage");
        if (r % 10 == 9) E("il2cpp_gc_collect", 2);
        uint64_t u = E("il2cpp_gc_get_used_size", 0); if (u > top) top = u;
    }
    int ok = 1;
    for (int i = 0; i < 64; i++) { snprintf(want, sizeof want, "keep me %d", i * 7919); ascii(E("il2cpp_gchandle_get_target", handles[i]), buf, sizeof buf); ok &= !strcmp(buf, want); }
    printf("      made %.0f MB of garbage; memory in use went from %.1f to at most %.1f MB\n", made / 1e6, base / 1e6, top / 1e6);
    check("objects held by handles survive garbage collection", ok);
    check("garbage is reclaimed", top < base + made / 2);
}

/* An error thrown while a lock is held passes through "clean up, then carry on throwing" code, which releases the lock. */
static void cleanup_test(uint64_t cor) {
    uint64_t k = cor ? E("il2cpp_class_from_name", cor, "System.Collections", "Hashtable") : 0, ctor = k ? E("il2cpp_class_get_method_from_name", k, ".ctor", 0) : 0;
    uint64_t sync = k ? E("il2cpp_class_get_method_from_name", k, "Synchronized", 1) : 0, held = method(cor, "System.Threading", "Monitor", "IsEntered", 1);
    if (!ctor || !sync) { check("Hashtable found", 0); return; }
    uint64_t t = E("il2cpp_object_new", k), h1 = E("il2cpp_gchandle_new", t, 1); invoke(ctor, t, 0);
    void *a[] = { (void *)t }; uint64_t st = invoke(sync, 0, a), h2 = E("il2cpp_gchandle_new", st, 1), sk = E("il2cpp_object_get_class", st);
    uint64_t add = E("il2cpp_class_get_method_from_name", sk, "Add", 2), count = E("il2cpp_class_get_method_from_name", sk, "get_Count", 0); int ok = 1;
    for (int i = 0; i < 200; i++) {
        void *bad[] = { 0, 0 }; uint64_t exc = 0; E("il2cpp_runtime_invoke", add, st, bad, &exc);
        ok &= exc && !strcmp((char *)E("il2cpp_class_get_name", E("il2cpp_object_get_class", exc)), "ArgumentNullException");
        char n[16]; snprintf(n, sizeof n, "%d", i); void *good[] = { (void *)E("il2cpp_string_new", n), 0 }; exc = 0; E("il2cpp_runtime_invoke", add, st, good, &exc); ok &= !exc;
    }
    uint64_t r = invoke(count, st, 0); ok &= r && *(int32_t *)E("il2cpp_object_unbox", r) == 200;
    check("errors thrown while a lock is held, 200 times", ok);
    if (held) { r = invoke(held, 0, a); check("the lock was released each time", r && !*(uint8_t *)E("il2cpp_object_unbox", r)); } else printf("SKIP  Monitor.IsEntered not found\n");
    E("il2cpp_gchandle_free", h1); E("il2cpp_gchandle_free", h2);
}

/* 2D simplex noise written out from the published algorithm (Gustavson/McEwan), to compare with the game's compiled C# */
static float fr(float x) { return x - floorf(x); }
static float md289(float x) { return x - floorf(x * (1.0f / 289.0f)) * 289.0f; }
static float perm(float x) { return md289((34.0f * x + 1.0f) * x); }
static float noise_ref(float x, float y) {
    const float C = 0.211324865405187f, F = 0.366025403784439f, W = 0.024390243902439f;
    float s = (x + y) * F, ix = floorf(x + s), iy = floorf(y + s), t = (ix + iy) * C, x0 = x - ix + t, y0 = y - iy + t;
    float i1 = x0 > y0 ? 1 : 0, j1 = 1 - i1, px[3] = { x0, x0 + C - i1, x0 - 0.577350269189626f }, py[3] = { y0, y0 + C - j1, y0 - 0.577350269189626f };
    float ox[3] = { 0, i1, 1 }, oy[3] = { 0, j1, 1 }, sum = 0; ix = md289(ix); iy = md289(iy);
    for (int k = 0; k < 3; k++) {
        float p = perm(perm(iy + oy[k]) + ix + ox[k]), m = 0.5f - px[k] * px[k] - py[k] * py[k]; if (m < 0) m = 0; m *= m; m *= m;
        float gx = 2 * fr(p * W) - 1, h = fabsf(gx) - 0.5f, a0 = gx - floorf(gx + 0.5f);
        m *= 1.79284291400159f - 0.85373472095314f * (a0 * a0 + h * h); sum += m * (a0 * px[k] + h * py[k]);
    }
    return 130.0f * sum;
}

/* Runs on several threads at once: strings are built, thrown at a parser and checked while every thread also causes
 * collections, so each is regularly stopped at an arbitrary instruction and scanned. */
static int t_every = 500;                                       /* GC_EVERY=<rounds> in the environment: collect more often */
static uint64_t t_upper, t_parse, t_domain; static volatile long t_errors, t_exceptions, t_rounds;
uint64_t il2cpp_thread_test(void *arg) {
    int id = (int)(intptr_t)arg; char in[64], want[64], got[64];
    uint64_t me = E("il2cpp_thread_attach", t_domain);
    for (int i = 0; i < 6000; i++) {
        snprintf(in, sizeof in, "thread %d round %d", id, i); snprintf(want, sizeof want, "THREAD %d ROUND %d", id, i);
        uint64_t exc = 0, r = E("il2cpp_runtime_invoke", t_upper, E("il2cpp_string_new", in), 0, &exc);
        ascii(r, got, sizeof got); if (exc || strcmp(got, want)) __atomic_fetch_add(&t_errors, 1, 5);
        snprintf(in, sizeof in, i % 4 ? "%d" : "bad %d", i * 31 + id);
        void *a[] = { (void *)E("il2cpp_string_new", in) }; exc = 0; r = E("il2cpp_runtime_invoke", t_parse, 0, a, &exc);
        if (i % 4 ? exc || !r || *(int32_t *)E("il2cpp_object_unbox", r) != i * 31 + id : !exc) __atomic_fetch_add(&t_errors, 1, 5);
        if (exc) __atomic_fetch_add(&t_exceptions, 1, 5);
        if (i % t_every == t_every - 1) E("il2cpp_gc_collect", 2);
        __atomic_fetch_add(&t_rounds, 1, 5);
    }
    E("il2cpp_thread_detach", me);
    return 0;
}
void host_run_threads(uint64_t (*fn)(void *), int n);
long il2cpp_test_rounds(void) { return __atomic_load_n(&t_rounds, 5); }
static void thread_test(uint64_t cor) {
    t_domain = E("il2cpp_domain_get", 0); t_upper = method(cor, "System", "String", "ToUpperInvariant", 0); t_parse = method(cor, "System", "Int32", "Parse", 1);
    if (getenv("GC_EVERY")) t_every = atoi(getenv("GC_EVERY"));
    host_run_threads(il2cpp_thread_test, 6);
    printf("      %ld rounds on 6 threads, %ld exceptions caught, %ld wrong results\n", t_rounds, t_exceptions, t_errors);
    check("6 threads with exceptions and garbage collection", t_rounds == 36000 && t_exceptions == 9000 && !t_errors);
}

/* fmod=<rva> powf=<rva>: prints a checksum of 200,000 results, which must be the same on every machine */
static uint64_t bits(double v) { uint64_t b; if (v != v) return 0x7ff8000000000000ull; memcpy(&b, &v, 8); return b; }
void crt_hashes(double (*dd)(uint32_t, double, double, int), int argc, char **argv) {
    for (int k = 0; k < argc; k++) {
        int single = !strncmp(argv[k], "powf=", 5); if (!single && strncmp(argv[k], "fmod=", 5)) continue;
        uint32_t rva = strtoul(argv[k] + 5, 0, 16); uint64_t s = 88172645463325252ull, h = 14695981039346656037ull;
        for (int i = 0; i < 200000; i++) {
            s ^= s << 13; s ^= s >> 7; s ^= s << 17;
            double x = ldexp((double)((int64_t)s >> 12), (int)(s % 60) - 45), y = ldexp((double)((int64_t)(s * 2654435761u) >> 12), (int)(s >> 8 & 63) - 60);
            if (i % 1000 == 0) x = i % 3000 ? INFINITY : 0;
            if (i % 1000 == 1) y = i % 3000 == 1 ? NAN : 0;
            if (single) { x = (float)(i % 7 ? fabs(x) / 4e9 + 1e-3 : x); y = (float)(i % 7 ? fmod(y, 12) : rint(fmod(y, 9))); }
            h = (h ^ bits(dd(rva, x, y, single))) * 1099511628211ull;
        }
        printf("      %.4s checksum %016llx\n", argv[k], (unsigned long long)h); fflush(stdout);
    }
}

int il2cpp_tests(call_t c, int argc, char **argv) {
    (void)argc; (void)argv; call = c;
    char buf[256];
    uint64_t n = 0; E("il2cpp_domain_get_assemblies", E("il2cpp_domain_get", 0), &n);
    printf("      %llu assemblies loaded\n", (unsigned long long)n);
    check("assemblies are registered", n > 100);
    uint64_t cor = image("mscorlib.dll");
    check("mscorlib image found", cor != 0);

    uint64_t s = E("il2cpp_string_new", "Cairn 8611");
    ascii(s, buf, sizeof buf);
    check("managed string round trip", !strcmp(buf, "Cairn 8611"));

    uint64_t m = method(cor, "System", "String", "ToUpperInvariant", 0);
    if (m) { ascii(invoke(m, s, 0), buf, sizeof buf); check("String.ToUpperInvariant", !strcmp(buf, "CAIRN 8611")); } else check("String.ToUpperInvariant exists", 0);

    m = method(cor, "System", "Int32", "Parse", 1);
    if (m) { void *a[] = { (void *)E("il2cpp_string_new", "-12345") }; uint64_t r = invoke(m, 0, a); check("Int32.Parse", r && *(int32_t *)E("il2cpp_object_unbox", r) == -12345); }
    else check("Int32.Parse exists", 0);
    if (m) {
        void *a[] = { (void *)E("il2cpp_string_new", "not a number") }; invoke(m, 0, a);
        check("Int32.Parse on bad text throws FormatException", last_exception && !strcmp((char *)E("il2cpp_class_get_name", E("il2cpp_object_get_class", last_exception)), "FormatException"));
    }

    cleanup_test(cor);
    m = method(cor, "System", "Math", "Pow", 2);
    if (m) { double x = 1.5, y = 10; void *a[] = { &x, &y }; uint64_t r = invoke(m, 0, a); double v = r ? *(double *)E("il2cpp_object_unbox", r) : 0; printf("      1.5^10 = %.6f\n", v); check("Math.Pow", v > 57.665038 && v < 57.665040); }
    else check("Math.Pow exists", 0);

    /* code from the game's own maths library, compiled from C# by the developers */
    uint64_t um = image("Unity.Mathematics.dll");
    m = method(um, "Unity.Mathematics", "noise", "snoise", 1);
    if (m) {
        int bad = 0; float worst = 0;
        for (int i = 0; i < 2000; i++) {
            float p[2] = { (i % 47) * 0.731f - 11.3f, (i % 59) * 0.417f - 9.1f }; void *a[] = { p }; uint64_t r = invoke(m, 0, a);
            float d = r ? fabsf(*(float *)E("il2cpp_object_unbox", r) - noise_ref(p[0], p[1])) : 9; if (d > worst) worst = d; if (!(d < 1e-4f)) bad++;
        }
        printf("      largest difference %g\n", worst);
        check("Unity.Mathematics noise equals an independent version at 2000 points", bad == 0);
    } else printf("SKIP  Unity.Mathematics noise not found\n");
    uint64_t g = image("TheGameBakers.Cairn.Global.dll");
    check("Cairn's own code image found", g != 0);
    if (g) printf("      %llu classes in it\n", (unsigned long long)E("il2cpp_image_get_class_count", g));
    gc_test(cor);
    thread_test(cor);
    printf(failed ? "RESULT: %d checks failed\n" : "RESULT: all checks passed\n", failed);
    return failed != 0;
}
