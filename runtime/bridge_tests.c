/* C# -> native -> C# calls as Unity's engine makes them (ARM only). */
#include <pthread.h>
#include "host_android.h"
#include "bridge.h"
typedef uint64_t (*call_t)(const char *, uint64_t, uint64_t, uint64_t, uint64_t);
static call_t call; static int failed;
#define E1(n, a) call(n, (uint64_t)(a), 0, 0, 0)
#define E2(n, a, b) call(n, (uint64_t)(a), (uint64_t)(b), 0, 0)
static void check(const char *w, int ok) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); fflush(stdout); failed += !ok; }
static uint64_t cls(const char *image, const char *ns, const char *name) {
    uint64_t n = 0, *a = (uint64_t *)E2("il2cpp_domain_get_assemblies", E1("il2cpp_domain_get", 0), &n);
    for (uint64_t i = 0; i < n; i++) { uint64_t m = E1("il2cpp_assembly_get_image", a[i]); if (!strcmp((char *)E1("il2cpp_image_get_name", m), image)) return call("il2cpp_class_from_name", m, (uint64_t)ns, (uint64_t)name, 0); }
    return 0;
}
static uint64_t method(uint64_t k, const char *name, int n) { return k ? call("il2cpp_class_get_method_from_name", k, (uint64_t)name, n, 0) : 0; }
static void icall(const char *name, void *fn) { E2("il2cpp_add_internal_call", name, native_register(name, fn)); }
static uint64_t invoke(uint64_t m, void **args, uint64_t *exc) { *exc = 0; return call("il2cpp_runtime_invoke", m, 0, (uint64_t)args, (uint64_t)exc); }
static float result(uint64_t boxed) { return boxed ? *(float *)E1("il2cpp_object_unbox", boxed) : -1; }

static uint64_t parse, bad_text; static int mode; static volatile int entered;
static float my_perlin(float x, float y) {
    entered++;
    if (mode == 1) { void *a[] = { (void *)bad_text }; uint64_t exc; invoke(parse, a, &exc); return exc ? x * 100 + y : -2; }      /* C# throws and is caught below us */
    if (mode == 2) { uint64_t e = call("il2cpp_exception_from_name_msg", E1("il2cpp_get_corlib", 0), (uint64_t)"System", (uint64_t)"InvalidOperationException", (uint64_t)"from native"); E1("il2cpp_raise_exception", e); }   /* flies over us */
    return x * 10 + y;
}
static float my_time(void) { return 0.0625f; }
static int threads_ok; static uint64_t perlin_m;
static void *outside(void *x) {                                 /* a thread the runtime did not make */
    uint64_t t = E1("il2cpp_thread_attach", E1("il2cpp_domain_get", 0)); int ok = 1; uint64_t exc;
    for (int i = 0; i < 1500; i++) {
        float a = i, b = (int)(intptr_t)x; void *p[] = { &a, &b }; ok &= result(invoke(perlin_m, p, &exc)) == a * 10 + b;
        char s[40]; snprintf(s, sizeof s, i % 5 ? "%d" : "x%d", i); void *q[] = { (void *)E1("il2cpp_string_new", s) }; uint64_t r = invoke(parse, q, &exc);
        ok &= i % 5 ? !exc && *(int *)E1("il2cpp_object_unbox", r) == i : exc != 0;
        if (i % 100 == 99) E1("il2cpp_gc_collect", 2);
    }
    E1("il2cpp_thread_detach", t); __atomic_fetch_add(&threads_ok, ok, 5); return 0;
}
int bridge_tests(call_t c) {
    call = c; uint64_t exc; float a = 3.5f, b = 0.25f; void *p[] = { &a, &b };
    uint64_t mathf = cls("UnityEngine.CoreModule.dll", "UnityEngine", "Mathf"), time = cls("UnityEngine.CoreModule.dll", "UnityEngine", "Time");
    icall("UnityEngine.Mathf::PerlinNoise", my_perlin); icall("UnityEngine.Time::get_deltaTime", my_time);
    perlin_m = method(mathf, "PerlinNoise", 2); parse = method(cls("mscorlib.dll", "System", "Int32"), "Parse", 1); bad_text = E1("il2cpp_string_new", "nope"); E2("il2cpp_gchandle_new", bad_text, 1);
    uint64_t dt = method(time, "get_deltaTime", 0);
    if (!perlin_m || !dt) { printf("      PerlinNoise %llx, deltaTime %llx\n", (long long)perlin_m, (long long)dt); check("engine methods found", 0); return failed; }
    check("C# calls a native function with two floats", result(invoke(perlin_m, p, &exc)) == 35.25f && !exc && entered == 1);
    check("native function without arguments returns a float", result(invoke(dt, 0, &exc)) == 0.0625f);
    mode = 1; check("C# error caught inside a native callback", result(invoke(perlin_m, p, &exc)) == 350.25f && !exc);
    mode = 2; int fine = 1; for (int i = 0; i < 1000; i++) { invoke(perlin_m, p, &exc); fine &= exc && !strcmp((char *)E1("il2cpp_class_get_name", E1("il2cpp_object_get_class", exc)), "InvalidOperationException"); }
    check("error raised by native code reaches C#, 1000 times", fine);
    mode = 0; check("calls still work afterwards", result(invoke(perlin_m, p, &exc)) == 35.25f && !exc);
    float (*guest)(float, float) = 0; (void)guest;
    pthread_t t[6]; for (int i = 0; i < 6; i++) pthread_create(&t[i], 0, outside, (void *)(intptr_t)i); 
    /* wait without blocking a collection: this thread is stopped by signal like any other */
    for (int i = 0; i < 6; i++) pthread_join(t[i], 0);
    check("6 threads made outside the runtime", threads_ok == 6);
    uint64_t f = shim_find("GetCurrentThreadId"); (void)f;
    for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, "il2cpp_string_length")) { int (*direct)(uint64_t) = (void *)(IMG + e->rva); check("native code calls a guest address directly", direct(bad_text) == 4); }
    return failed;
}
