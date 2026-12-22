/* Measures what each graphics setting costs: QSWEEP=<file> [QSTEP=<seconds per setting>], started by creating that file; QCOUNT=<n> stops after n settings. Off otherwise.
 * One setting at a time is changed in the game's own current preset and applied with CurrentQualitySettingsHasChanged; "base" steps in between show drift.
 * Prints one line per step: frames per second, main thread time per frame and the clock, to be lined up with the GPU counters read from outside. */
#include <time.h>
#include <unistd.h>
#include "host_android.h"
enum { RES = 0x18, CULL = 0x20, IMAGE = 0x28, LIGHT = 0x30, ENV = 0x38, ROCK = 0x40, DECALS = 0x100, LIGHTS = 0x200 };
typedef struct { int part, at, size; double value; } change;                    /* size 1 bool, 4 int, -4 float */
typedef struct { const char *name; change c[14]; } sweep_step;
#define ALL_CHEAP {LIGHT,0x25,1,0},{LIGHT,0x26,1,0},{LIGHT,0x20,-4,1},{IMAGE,0x26,1,1},{IMAGE,0x1c,1,1},{IMAGE,0x1d,1,1},{LIGHTS,0x10,-4,.5},{LIGHTS,0x14,-4,2},{DECALS,0x10,-4,.75},{DECALS,0x14,-4,2},{ENV,0x28,4,999},{ENV,0x18,-4,.8}
static const sweep_step sweep[] = {
    {"base",{{0}}}, {"3D at 25%",{{RES,0x18,4,25}}}, {"3D at 50%",{{RES,0x18,4,50}}}, {"3D at 75%",{{RES,0x18,4,75}}}, {"3D at 75% with FSR",{{RES,0x18,4,75},{RES,0x24,4,20}}},
    {"base",{{0}}}, {"contact AO off",{{LIGHT,0x25,1,0}}}, {"far shadows off",{{LIGHT,0x26,1,0}}}, {"shadow distance 1",{{LIGHT,0x20,-4,1}}}, {"shadow maps low",{{LIGHT,0x1c,4,0}}},
    {"base",{{0}}}, {"bloom off",{{IMAGE,0x26,1,1}}}, {"colour grading off",{{IMAGE,0x25,1,1}}}, {"outlines off",{{IMAGE,0x24,1,1}}}, {"anti-aliasing off",{{IMAGE,0x1c,1,1}}}, {"sharpening off",{{IMAGE,0x1d,1,1}}},
    {"base",{{0}}}, {"fog at 1/4",{{IMAGE,0x20,4,4}}}, {"lights as Switch 2",{{LIGHTS,0x10,-4,.5},{LIGHTS,0x14,-4,2}}}, {"decals as Switch 2",{{DECALS,0x10,-4,.75},{DECALS,0x14,-4,2}}}, {"depth pre-pass on",{{CULL,0x19,1,1}}},
    {"base",{{0}}}, {"micro meshes off",{{ENV,0x28,4,999}}}, {"detail distance 0.8",{{ENV,0x18,-4,.8}}}, {"textures half size",{{ENV,0x24,4,1}}}, {"occlusion culling off",{{CULL,0x18,1,0}}},
    {"base",{{0}}}, {"all cheap ones",{ALL_CHEAP}}, {"all cheap ones, 3D at 75%",{ALL_CHEAP,{RES,0x18,4,75}}}, {"base",{{0}}} };
static uint8_t *sweep_part(uint8_t *q, int part) {
    if (part == DECALS || part == LIGHTS) { uint8_t *c = *(uint8_t **)(q + CULL); return c ? *(uint8_t **)(c + (part == DECALS ? 0x20 : 0x28)) : 0; }
    return *(uint8_t **)(q + part);
}
static double seconds(int clock) { struct timespec t; clock_gettime(clock, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void quality_sweep(void) {
    static int state = -1, step = -1; static const char *file; static double begin, from, cpu0, length; static int frames; static uint8_t saved[16][4], *where[16]; static int nsaved;
    if (state < 0) { const char *e = getenv("QSWEEP"); state = e != 0; if (e) { file = e; length = getenv("QSTEP") ? atof(getenv("QSTEP")) : 3; } }
    if (!state) return;
    double now = seconds(CLOCK_MONOTONIC); if (now < begin) return;
    if (state == 1) { if (access(file, F_OK)) { begin = now + 1; return; } unlink(file); state = 2; step = -1; }
    if (step >= 0) {
        if (now < from) return;                                                  /* the first part of a step is for settling */
        if (!cpu0) { cpu0 = seconds(CLOCK_THREAD_CPUTIME_ID); from = now; frames = 0; return; }
        frames++; if (now - from < length * .7) return;
        double cpu = seconds(CLOCK_THREAD_CPUTIME_ID) - cpu0;
        fprintf(stderr, "SWEEP %.3f %.3f %.2f %.2f %s\n", seconds(CLOCK_BOOTTIME) - (now - from), seconds(CLOCK_BOOTTIME), frames / (now - from), cpu / frames * 1e3, sweep[step].name);
        for (int i = nsaved; i--;) memcpy(where[i], saved[i], 4);
        nsaved = 0;
    }
    uint64_t base = (uint64_t)IMG, tweak = call_guest(base + 0x36a1b10, 0, 0, 0, 0), q = tweak ? call_guest(base + 0x36a3a30, tweak, 0, 0, 0) : 0;
    if (!q) { state = 0; fprintf(stderr, "SWEEP no settings\n"); return; }
    if (++step == (getenv("QCOUNT") ? atoi(getenv("QCOUNT")) : (int)(sizeof sweep / sizeof *sweep))) { state = 1; call_guest(base + 0x36a3470, 0, 0, 0, 0); fprintf(stderr, "SWEEP done\n"); return; }
    if (!step) fprintf(stderr, "SWEEP threading mode %d\n", ((int (*)(void))(engine_base + 0x6a8f88))());   /* SystemInfo.renderingThreadingMode: 2 render thread, 3 legacy jobs, 4 native, 5 native without render thread, 6 split */
    if (!step) { int *r = *(int **)(q + RES), *l = *(int **)(q + LIGHT); fprintf(stderr, "SWEEP preset %d: resolution %d max %d upscaling %d shadow distance %g\n", *(int *)(q + 0x10), r[6], r[7], r[9], *(float *)(l + 8)); }
    for (const change *k = sweep[step].c; k->size; k++) {
        uint8_t *p = sweep_part((uint8_t *)q, k->part); if (!p) continue;
        p += k->at; where[nsaved] = p; memcpy(saved[nsaved++], p, 4);
        if (k->size == 1) *p = k->value != 0; else if (k->size == 4) *(int *)p = k->value; else *(float *)p = k->value;
    }
    call_guest(base + 0x36a3470, 0, 0, 0, 0); from = now + length * .3; cpu0 = 0;
}
