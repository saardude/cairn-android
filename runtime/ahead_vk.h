/* Rocks hide what is behind them. Included by engine_android.c.
 *
 * The world is thousands of rocks pushed into each other, five or six layers deep on the screen. A graphics chip skips what lies behind a nearer surface, but only
 * if it knows for sure that the surface is there, and the game's rock shader can throw pixels away: that is how it cuts the cracks and holds into the walls. So
 * every hidden layer was worked out in full: 10 of the 29 ms of a picture at the first bivouac.
 * Taking the cutting out would fill the cracks. Instead every such rock is drawn twice: first with a shader of one line and no cutting, everything AH_METERS further
 * from the camera, then as the game wants it. What is well behind a rock is now skipped, and a crack, which is as deep as a hand, is still in front of the first
 * drawing. What the first one paints is always painted over: by the rock itself, or in a crack by what is in it.
 *   Tried on the Thor: the chip builds its rough map of the depth only if the drawing has a pixel shader, writes all colours and passes every stencil test; with
 * depth alone or a stencil mask everything got slower. A tenth of a meter gives 4.9 ms, 0.4 m 4.1 ms, 0.8 m 3.3 ms; no cutting at all would give 8.3.
 * The same shader cuts the rock around the player's own room, and lets things fade; the first drawing would be in the way there, so ahead_pause() and ahead_fading() stop it. Rocks with a real
 * hole are left out: holes.h.
 * The few parts of Vulkan's interface needed are declared here: the build on the device has no Vulkan headers. CAIRN_AHEAD=0 leaves the engine's Vulkan alone. */
#include <stdint.h>
typedef void *(*ah_get)(void *, const char *);
typedef struct { uint32_t type; const void *next; uint32_t flags, stage; uint64_t module; const char *name; const void *special; } ah_stage;
typedef struct { uint32_t type; const void *next; uint32_t flags, test, write, compare, bounds, stencil, front[7], back[7]; float low, high; } ah_depth;
typedef struct { uint32_t type; const void *next; uint32_t flags, logic, op, n; const uint32_t (*to)[8]; float k[4]; } ah_blend;
typedef struct { uint32_t type; const void *next; uint32_t flags, nstages; const ah_stage *stages; const void *vertex, *assembly, *tess, *viewport, *raster, *samples; const ah_depth *depth; const ah_blend *blend; const void *dynamic; uint64_t layout, pass; uint32_t subpass; uint64_t base; int32_t base_index; } ah_pipeline;
typedef struct { uint32_t type; const void *next; uint32_t flags; size_t size; const uint32_t *code; } ah_module;
static const uint32_t ah_plain[] = {      /* void main() { a = b = c = d = vec4(0.0); }, four colours */
    0x7230203, 0x10000, 0xd000a, 0xf, 0x0, 0x20011, 0x1, 0x6000b, 0x1, 0x4c534c47, 0x6474732e, 0x3035342e, 0x0, 0x3000e, 0x0, 0x1, 0x9000f, 0x4, 0x4, 0x6e69616d, 0x0, 0x9, 0xa, 0xb, 0xc, 0x30010, 0x4, 0x7, 0x40047, 0x9, 0x1e, 0x0, 0x40047, 0xa, 0x1e, 0x1, 0x40047, 0xb, 0x1e, 0x2, 0x40047, 0xc, 0x1e, 0x3, 0x20013, 0x2, 0x30021, 0x3, 0x2, 0x30016, 0x6, 0x20, 0x40017, 0x7, 0x6, 0x4, 0x40020, 0x8, 0x3, 0x7, 0x4003b, 0x8, 0x9, 0x3, 0x4003b, 0x8, 0xa, 0x3, 0x4003b, 0x8, 0xb, 0x3, 0x4003b, 0x8, 0xc, 0x3, 0x4002b, 0x6, 0xd, 0x0, 0x7002c, 0x7, 0xe, 0xd, 0xd, 0xd, 0xd, 0x50036, 0x2, 0x4, 0x0, 0x3, 0x200f8, 0x5, 0x3003e, 0xc, 0xe, 0x3003e, 0xb, 0xe, 0x3003e, 0xa, 0xe, 0x3003e, 0x9, 0xe, 0x100fd, 0x10038 };
static uint64_t ah_plain_module; static ah_get ah_instance_proc, ah_device_proc;
static int (*ah_create_module)(void *, const ah_module *, const void *, uint64_t *), (*ah_create)(void *, uint64_t, uint32_t, const ah_pipeline *, const void *, uint64_t *);
static void (*ah_destroy)(void *, uint64_t, const void *), (*ah_destroy_module)(void *, uint64_t, const void *), (*ah_bind)(void *, uint32_t, uint64_t), (*ah_draw)(void *, uint32_t, uint32_t, uint32_t, int32_t, uint32_t);
enum { AH_PIPES = 4096, AH_MODULES = 8192, AH_BIG = 80000 };    /* the rock shaders are the only ones of more than 80 kB */
static struct { uint64_t pipe, first; } ah_pipes[AH_PIPES]; static uint64_t ah_cutting[AH_MODULES]; static pthread_mutex_t ah_lock = PTHREAD_MUTEX_INITIALIZER; static int ah_npipes; static volatile int ah_on, ah_wait; static volatile unsigned ah_done, ah_changed; static volatile double ah_until; static const float AH_METERS = .4f;
static const uint8_t *volatile ah_without; void ahead_without(const uint8_t *counts) { ah_without = counts; }       /* holes.h: by number of corners, modulo 65521 */
void ahead_want(int on) { ah_on = on; }
static double ah_clock(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
void ahead_pause(int on) { __atomic_add_fetch(&ah_wait, on ? 1 : -1, __ATOMIC_RELAXED); }          /* while the player is inside a room */
void ahead_fading(void) { ah_until = ah_clock() + .25; }        /* something fades now */
unsigned ahead_draws(void) { return ah_done; }
/* The same vertex shader, but everything <meters> further from the camera: z = z * w / (w + meters) is put in front of its only return. w is the distance; the shader
 * already has a pointer to the place of the vertex, because the engine turns the picture over in the last lines ("%p = OpAccessChain %pointer %place %zero %one"). */
static uint32_t *ah_moved(const uint32_t *w, size_t n, float meters, size_t *size) {
    uint32_t real = 0, whole = 0, lib = 0, chain = 0, ret = 0, returns = 0, fun = 0, id = w[3], k;
    for (k = 5; k < n && w[k] >> 16; k += w[k] >> 16) { uint32_t op = w[k] & 0xffff; if (op == 22 && w[k + 2] == 32) real = w[k + 1]; if (op == 21 && w[k + 2] == 32 && !w[k + 3]) whole = w[k + 1]; if (op == 11) lib = w[k + 1]; if (op == 54) { if (fun) return 0; fun = k; } if (op == 65 && w[k] >> 16 == 6) chain = k; if (op == 253) ret = k, returns++; }
    if (!real || !whole || !lib || !fun || !chain || returns != 1 || k != n || ret - chain > 12) return 0; uint32_t bits; memcpy(&bits, &meters, 4);
    uint32_t add1[] = { 4 << 16 | 43, real, id, bits, 4 << 16 | 43, real, id + 1, 0, 4 << 16 | 43, whole, id + 2, 2, 4 << 16 | 43, whole, id + 3, 3 }, ptr = w[chain + 1], place = w[chain + 3], zero = w[chain + 4];
    uint32_t add2[] = { 6 << 16 | 65, ptr, id + 4, place, zero, id + 2, 4 << 16 | 61, real, id + 5, id + 4, 6 << 16 | 65, ptr, id + 6, place, zero, id + 3, 4 << 16 | 61, real, id + 7, id + 6, 7 << 16 | 12, real, id + 8, lib, 40, id + 7, id + 1,      /* 40: FMax */
        5 << 16 | 129, real, id + 9, id + 8, id, 5 << 16 | 136, real, id + 10, id + 8, id + 9, 5 << 16 | 133, real, id + 11, id + 5, id + 10, 3 << 16 | 62, id + 4, id + 11 };
    uint32_t *o = malloc((n + 80) * 4), *q = o; memcpy(q, w, fun * 4); q += fun; memcpy(q, add1, sizeof add1); q += sizeof add1 / 4; memcpy(q, w + fun, (ret - fun) * 4); q += ret - fun; memcpy(q, add2, sizeof add2); q += sizeof add2 / 4; memcpy(q, w + ret, (n - ret) * 4); q += n - ret; o[3] = id + 12; *size = (q - o) * 4; return o;
}
static struct { uint64_t m, moved; } ah_vs[AH_MODULES];
static int ah_my_create_module(void *d, const ah_module *i, const void *a, uint64_t *out) {
    int r = ah_create_module(d, i, a, out); if (r) return r;
    if (i->size > 8000 && i->size < AH_BIG && (i->code[5] & 0xffff) == 17) { size_t e = 5; while (e < i->size / 4 && (i->code[e] & 0xffff) != 15) e += i->code[e] >> 16; if (e < i->size / 4 && i->code[e + 1] == 0) {        /* a vertex shader */
        size_t l; uint32_t *c = ah_moved(i->code, i->size / 4, AH_METERS, &l); uint64_t v = 0; if (c) { ah_module j = *i; j.code = c; j.size = l; if (ah_create_module(d, &j, a, &v)) v = 0; free(c); }
        if (v) { pthread_mutex_lock(&ah_lock); int k = 0; while (k < AH_MODULES && ah_vs[k].m) k++; if (k < AH_MODULES) ah_vs[k].m = *out, ah_vs[k].moved = v; pthread_mutex_unlock(&ah_lock); if (k == AH_MODULES) ah_destroy_module(d, v, a); } } }
    if (i->size < AH_BIG) return r; int cuts = 0; const uint32_t *w = i->code; size_t n = i->size / 4;
    for (size_t k = 5; k < n && w[k] >> 16; k += w[k] >> 16) if ((w[k] & 0xffff) == 252) { cuts = 1; break; }        /* OpKill */
    if (cuts) { pthread_mutex_lock(&ah_lock); for (int k = 0; k < AH_MODULES; k++) if (!ah_cutting[k]) { ah_cutting[k] = *out; break; } pthread_mutex_unlock(&ah_lock); } return r;
}
static int ah_cuts(uint64_t m) { for (int k = 0; k < AH_MODULES; k++) if (ah_cutting[k] == m) return 1; return 0; }
static void ah_my_destroy_module(void *d, uint64_t m, const void *a) {
    uint64_t v = 0; pthread_mutex_lock(&ah_lock); for (int k = 0; m && k < AH_MODULES; k++) { if (ah_cutting[k] == m) ah_cutting[k] = 0; if (ah_vs[k].m == m) v = ah_vs[k].moved, ah_vs[k].m = 0; } pthread_mutex_unlock(&ah_lock); if (v) ah_destroy_module(d, v, a); ah_destroy_module(d, m, a);
}
static int ah_my_create(void *d, uint64_t cache, uint32_t n, const ah_pipeline *i, const void *a, uint64_t *out) {
    int r = ah_create(d, cache, n, i, a, out); if (r) return r;
    for (uint32_t k = 0; k < n; k++) {
        const ah_pipeline *p = &i[k]; const ah_stage *vertex = 0; int cuts = 0; if (!p->depth || !p->blend || p->blend->n < 4 || !p->depth->test || !p->depth->write || p->depth->compare != 6 || p->next) continue;
        pthread_mutex_lock(&ah_lock); for (uint32_t s = 0; s < p->nstages; s++) { if (p->stages[s].stage == 1) vertex = &p->stages[s]; else if (p->stages[s].stage == 16) cuts = ah_cuts(p->stages[s].module); else cuts = -99; } pthread_mutex_unlock(&ah_lock);
        if (!vertex || cuts != 1 || ah_npipes >= AH_PIPES) continue;
        uint64_t moved = 0, first; pthread_mutex_lock(&ah_lock); for (int m = 0; m < AH_MODULES; m++) if (ah_vs[m].m == vertex->module) { moved = ah_vs[m].moved; break; } if (!ah_plain_module) { ah_module j = { 16, 0, 0, sizeof ah_plain, ah_plain }; ah_create_module(d, &j, 0, &ah_plain_module); } pthread_mutex_unlock(&ah_lock);
        if (!moved || !ah_plain_module) continue; ah_stage st[2] = { *vertex, { 18, 0, 0, 16, ah_plain_module, "main", 0 } }; st[0].module = moved; ah_pipeline q = *p; q.stages = st; q.nstages = 2; q.flags &= ~4u; q.base = 0; q.base_index = -1; if (ah_create(d, cache, 1, &q, a, &first)) continue;
        pthread_mutex_lock(&ah_lock); int at = 0; while (at < ah_npipes && ah_pipes[at].pipe) at++; if (at < AH_PIPES) { ah_pipes[at].first = first; ah_pipes[at].pipe = out[k]; if (at == ah_npipes) ah_npipes++; ah_changed++; } pthread_mutex_unlock(&ah_lock);
    }
    return r;
}
static void ah_my_destroy(void *d, uint64_t p, const void *a) {
    uint64_t first = 0; pthread_mutex_lock(&ah_lock); for (int k = 0; p && k < ah_npipes; k++) if (ah_pipes[k].pipe == p) { first = ah_pipes[k].first; ah_pipes[k].pipe = 0; ah_changed++; break; } pthread_mutex_unlock(&ah_lock);
    if (first) ah_destroy(d, first, a); ah_destroy(d, p, a);
}
static __thread void *ah_cb; static __thread uint64_t ah_pipe, ah_first; static __thread unsigned ah_known;
static void ah_my_bind(void *cb, uint32_t point, uint64_t p) {
    ah_bind(cb, point, p); if (point) return; ah_cb = cb; unsigned now = __atomic_load_n(&ah_changed, __ATOMIC_ACQUIRE); if (p == ah_pipe && now == ah_known) return; ah_known = now; ah_pipe = p; ah_first = 0; for (int k = 0; k < ah_npipes; k++) if (ah_pipes[k].pipe == p) { ah_first = ah_pipes[k].first; break; }
}
static void ah_my_draw(void *cb, uint32_t n, uint32_t models, uint32_t from, int32_t base, uint32_t first) {
    const uint8_t *not = ah_without; if (ah_first && cb == ah_cb && ah_on && not && !not[n % 65521] && ah_wait <= 0 && (ah_until == 0 || ah_clock() > ah_until)) { ah_bind(cb, 0, ah_first); ah_draw(cb, n, models, from, base, first); ah_bind(cb, 0, ah_pipe); ah_done++; }
    ah_draw(cb, n, models, from, base, first);
}
static void *ah_instead(const char *n, void *f) {
    if (!f) return 0;
#define AH(name, keep, mine) if (!strcmp(n, name)) { keep = (void *)f; return (void *)mine; }
    AH("vkCreateShaderModule", ah_create_module, ah_my_create_module) AH("vkDestroyShaderModule", ah_destroy_module, ah_my_destroy_module) AH("vkCreateGraphicsPipelines", ah_create, ah_my_create) AH("vkDestroyPipeline", ah_destroy, ah_my_destroy)
    AH("vkCmdBindPipeline", ah_bind, ah_my_bind) AH("vkCmdDrawIndexed", ah_draw, ah_my_draw) return f;
}
static void *ah_my_device_proc(void *d, const char *n) { return ah_instead(n, ah_device_proc(d, n)); }
static void *ah_my_instance_proc(void *i, const char *n) {
    void *f = ah_instance_proc(i, n); if (f && !strcmp(n, "vkGetDeviceProcAddr")) { ah_device_proc = (ah_get)f; return (void *)ah_my_device_proc; } return f && !strcmp(n, "vkGetInstanceProcAddr") ? (void *)ah_my_instance_proc : ah_instead(n, f);
}
static void *ah_dlsym(void *lib, const char *n) {               /* what the engine gets when it looks for Vulkan */
    void *f = dlsym(lib, n); if (f && !strcmp(n, "vkGetInstanceProcAddr")) { ah_instance_proc = (ah_get)f; return (void *)ah_my_instance_proc; } if (f && !strcmp(n, "vkGetDeviceProcAddr")) { ah_device_proc = (ah_get)f; return (void *)ah_my_device_proc; } return ah_instead(n, f);
}
