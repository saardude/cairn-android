/* Windows x64 -> ARM64 calls. The first four arguments are in rcx rdx r8 r9 or xmm0-3 depending on their position; ARM64 numbers
 * integer and floating point arguments separately. Cairn passes no structs by value to the engine (icalls.py checks this). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host_android.h"
#include "bridge.h"

/* how: 0 as native_call works it out; 3 at most four integers, returns one or nothing; 1 at most four arguments, whose places are in x and v; 2 five to eight integers. real: returns a float */
typedef struct { const char *name, *sig; void *fn; uint8_t how, real, x[4], v[4]; } native;
static native natives[MAX_NATIVE]; static volatile int nnatives;
typedef struct { uint64_t x[8], v[8], x0, v0; } regs;
void native_invoke(regs *r, void *fn, const uint64_t *stack, uint64_t nstack);
__asm__(".globl native_invoke\n.hidden native_invoke\nnative_invoke:\n"
"stp x29,x30,[sp,#-32]!\nstp x19,x20,[sp,#16]\nmov x29,sp\nmov x19,x0\nmov x16,x1\n"
"add x9,x3,#1\nand x9,x9,#~1\nsub sp,sp,x9,lsl #3\nmov x10,sp\n1: cbz x3,2f\nldr x11,[x2],#8\nstr x11,[x10],#8\nsub x3,x3,#1\nb 1b\n2:\n"
"ldp d0,d1,[x19,#64]\nldp d2,d3,[x19,#80]\nldp d4,d5,[x19,#96]\nldp d6,d7,[x19,#112]\n"
"ldp x0,x1,[x19]\nldp x2,x3,[x19,#16]\nldp x4,x5,[x19,#32]\nldp x6,x7,[x19,#48]\nblr x16\n"
"str x0,[x19,#128]\nstr d0,[x19,#136]\nmov sp,x29\nldp x19,x20,[sp,#16]\nldp x29,x30,[sp],#32\nret\n");

static int same(const char *a, const char *b) {                 /* a may end in "(types)"; nested types are written with / or + */
    for (;; a++, b++) { char x = *a == '+' ? '/' : *a == '(' ? 0 : *a, y = *b == '+' ? '/' : *b; if (x != y) return (unsigned char)x - (unsigned char)y; if (!x) return 0; }
}
static const char *find_sig(const icall_sig *t, int n, const char *name) {
    int lo = 0, hi = n; while (lo < hi) { int m = (lo + hi) / 2, k = same(name, t[m].name); if (!k) return t[m].sig; if (k > 0) lo = m + 1; else hi = m; } return 0;
}
uint64_t native_register(const char *name, void *fn) {
    int i = __atomic_fetch_add(&nnatives, 1, __ATOMIC_SEQ_CST); if (i >= MAX_NATIVE) abort();
    native *n = &natives[i]; *n = (native){ strdup(name), find_sig(icall_sigs, icall_nsigs, name), fn };
    if (n->sig) {
        int count = strlen(n->sig) - 1, reals = 0, nx = 0, nv = 0; for (int k = 0; k < count; k++) reals += n->sig[k + 1] != 'i';
        for (int k = 0; k < count && k < 4; k++) if (n->sig[k + 1] == 'i') n->x[nx++] = k; else n->v[nv++] = k;
        n->real = n->sig[0] == 'f' || n->sig[0] == 'd'; n->how = count <= 4 ? reals || n->real ? 1 : 3 : count <= 8 && !reals ? 2 : 0;
    }
    return NATIVE_BASE + 16 * i;
}
void *native_named(const char *name) { for (int i = 0; i < nnatives && i < MAX_NATIVE; i++) if (natives[i].name && !same(name, natives[i].name)) return natives[i].fn; return 0; }      /* the engine's function behind a C# declaration, to call it directly */
void *native_pointer(uint64_t g) { uint64_t i = (g - NATIVE_BASE) / 16; return g >= NATIVE_BASE && i < (uint64_t)nnatives ? natives[i].fn : 0; }

void native_call(cpu *c, uint64_t target) {
    if (target >= NATIVE_BASE && !verbose) {                    /* nearly all calls: no more than the registers have to be filled. Unused ones get something harmless */
        native *n = &natives[(target - NATIVE_BASE) / 16]; uint64_t a[4] = { c->r[1], c->r[2], c->r[8], c->r[9] }, got = 0; double real = 0; void *fn = n->fn;
        if (__builtin_expect(n->how == 3, 1)) { got = ((uint64_t (*)(uint64_t, uint64_t, uint64_t, uint64_t))fn)(a[0], a[1], a[2], a[3]); __asm__ volatile("" : : "r"(a) : "memory"); c->r[0] = got; return; }
        if (n->how == 1) {
            double v0 = c->v[n->v[0]].d[0], v1 = c->v[n->v[1]].d[0], v2 = c->v[n->v[2]].d[0], v3 = c->v[n->v[3]].d[0];
            typedef uint64_t (*whole)(uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double); typedef double (*part)(uint64_t, uint64_t, uint64_t, uint64_t, double, double, double, double);
            if (n->real) real = ((part)fn)(a[n->x[0]], a[n->x[1]], a[n->x[2]], a[n->x[3]], v0, v1, v2, v3); else got = ((whole)fn)(a[n->x[0]], a[n->x[1]], a[n->x[2]], a[n->x[3]], v0, v1, v2, v3);
        } else if (n->how == 2) {
            const uint64_t *s = (const uint64_t *)(c->r[4] + 0x28); int last = n->sig[6] ? n->sig[7] ? n->sig[8] ? 3 : 2 : 1 : 0;      /* only as many as there are */
            uint64_t s0 = s[0], s1 = last > 0 ? s[1] : 0, s2 = last > 1 ? s[2] : 0, s3 = last > 2 ? s[3] : 0;
            typedef uint64_t (*whole)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t); typedef double (*part)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
            if (n->real) real = ((part)fn)(a[0], a[1], a[2], a[3], s0, s1, s2, s3); else got = ((whole)fn)(a[0], a[1], a[2], a[3], s0, s1, s2, s3);
        } else goto any;
        __asm__ volatile("" : : "r"(a) : "memory");             /* the objects handed over stay on this stack during the call, where the collector sees them */
        if (n->real) c->v[0].d[0] = real, c->v[0].q[1] = 0; else c->r[0] = got;
        return;
    }
any:;
    regs r; uint64_t stack[24], rsp = c->r[4]; int nx = 0, nv = 0, ns = 0; const char *sig = "iiiiiiiii"; void *fn = (void *)target;   /* unnamed callbacks: integers and pointers only */
    if (target >= NATIVE_BASE) {
        native *n = &natives[(target - NATIVE_BASE) / 16]; sig = n->sig; fn = n->fn;
        if (verbose) fprintf(stderr, "  engine: %s %s\n", n->name, sig ? sig : "?");
        if (!sig) { fprintf(stderr, "no signature for %s\n", n->name); die(c, "engine function without a signature", target); }
    }
    for (int i = 0; sig[i + 1]; i++) {
        int f = sig[i + 1] != 'i'; uint64_t v;
        if (i > 3) v = *(uint64_t *)(rsp + 0x28 + 8 * (i - 4)); else if (f) v = c->v[i].q[0]; else v = i == 0 ? c->r[1] : i == 1 ? c->r[2] : i == 2 ? c->r[8] : c->r[9];
        if (f && nv < 8) r.v[nv++] = v; else if (!f && nx < 8) r.x[nx++] = v; else stack[ns++] = v;
    }
    native_invoke(&r, fn, stack, ns);
    c->r[0] = r.x0; if (sig[0] == 'f' || sig[0] == 'd') c->v[0].q[0] = r.v0, c->v[0].q[1] = 0;
}

/* The engine called a guest address, such as a delegate's function pointer: on_fault() sends it here with the address in x16.
 * Arguments are passed on as integers in order, and also as floats by position. */
__attribute__((visibility("hidden"))) uint64_t native_from_guest(uint64_t *x, double *d) {
    cpu *c = rt_current(); for (int i = 0; i < 4; i++) c->v[i].d[0] = d[i];
    if (verbose) fprintf(stderr, "  engine calls guest function %llx\n", (unsigned long long)(x[8] - (uint64_t)IMG));
    uint64_t r = call_guest8(x[8], x); d[0] = c->v[0].d[0]; return r;
}
__asm__(".globl native_from_guest_address\n.hidden native_from_guest_address\nnative_from_guest_address:\n"
"stp x29,x30,[sp,#-160]!\nmov x29,sp\nstp x0,x1,[sp,#16]\nstp x2,x3,[sp,#32]\nstp x4,x5,[sp,#48]\nstp x6,x7,[sp,#64]\nstr x16,[sp,#80]\n"
"stp d0,d1,[sp,#96]\nstp d2,d3,[sp,#112]\nadd x0,sp,#16\nadd x1,sp,#96\nbl native_from_guest\nldr d0,[sp,#96]\nldp x29,x30,[sp],#160\nret\n");
