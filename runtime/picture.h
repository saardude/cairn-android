/* Picture levels that can be changed while playing. Included by game_patches.c; picture_tick() runs once per frame on
 * the game's main thread.
 *   0 Original   the game's own Low, untouched
 * In all of them rocks hide what is behind them (ahead_vk.h), which changes nothing in the picture. Smooth and Smooth+ keep every rock at the detail of Original and the
 * small holds at full detail at any distance (walls.h): the player reads the wall from the ground.
 *   1 Smooth     every pixel still drawn at full size; less work nobody looks for: see SMOOTH
 *   2 Smooth+    made for frame rate, with the game's black outlines, its grass and its leafy trees: Smooth's other savings, simpler models from a little nearer
 *                (the most detailed ones stay: without them the trees turn into blobs), the 3D picture at 90% of its width and height, a few scripts in every
 *                second frame (cheaper.h), and the game's main thread before all others. Enlarged bilinearly, which leaves the game's own smoothing of edges on:
 *                with FSR the game turns that off, and then sharpens the steps twice, which made outlines jagged with bright rims. See PLUS
 * The changes are made in the game's current preset object and announced with its own CurrentQualitySettingsHasChanged, so nothing is saved: the game's
 * settings file and menu do not know about them. CAIRN_PICTURE=<level> is the level to start with (Smooth+ if it is not given), the second screen changes it.
 * CAIRN_LOG=1 writes frame times, load and temperature to performance.txt every 5 seconds. */
#include <dirent.h>
#include <math.h>
#include <dlfcn.h>
#include <sched.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include "host_android.h"
enum { P_RES = 0x18, P_CULL = 0x20, P_IMAGE = 0x28, P_LIGHT = 0x30, P_ENV = 0x38, P_DECALS = 0x100, P_LIGHTS = 0x200, P_FILTER = 1, P_SEARCH = 2, P_THREADS = 3, P_EFFECTS = 4, P_SELDOM = 6, P_WALLS = 7, P_AHEAD = 8, P_WAKE = 9, P_FASTER = 10, P_SHADER = 5 };     /* parts of the preset; the last two are not in it */
typedef struct { int part, at, size; double value; } p_change;                   /* size 1 bool, 4 int, -4 float */
typedef struct { const char *name; p_change c[32]; } p_look;
__attribute__((weak)) extern void (*engine_filtering)(int, int); __attribute__((weak)) void engine_lookup(int ours);
__attribute__((weak)) void sound_state(unsigned long *dry, unsigned long *late, int *aim, int *lowest); unsigned long host_fixups(void);

/* The engine is told to filter every texture at 9x or more, also those made for 1x. 4x is still sharp on ground seen at an angle. */
#define FILTER(n) {P_FILTER,0,4,n}
/* PC Low copies four screen-sized buffers for every decal in view; the Switch 2 version once per frame. Its distances for decals and lights. */
#define DECALS_ONCE {P_DECALS,0x18,1,1}
#define DECALS_NEAR {P_DECALS,0x10,-4,.5},{P_DECALS,0x14,-4,2}
#define LIGHTS_NEAR {P_LIGHTS,0x10,-4,.75},{P_LIGHTS,0x14,-4,2}
#define NO_GRASS {P_ENV,0x28,4,999}
#define NO_OUTLINES {P_IMAGE,0x24,1,1}
#define DETAIL(x) {P_ENV,0x18,-4,x}
#define WALLS {P_WALLS,0,-4,1.5},{P_WALLS,1,-4,50}              /* rocks; and holds, cracks and ledges smaller than a meter */
#define SIZE(n) {P_RES,0x18,4,n},{P_RES,0x24,4,1}               /* enlarged bilinearly: with FSR the game turns its smoothing of edges off */
#define FIRST {P_THREADS,0,4,1}
#define NEAR FILTER(4),DECALS_ONCE,DECALS_NEAR,LIGHTS_NEAR
#define LESS NEAR,NO_GRASS,DETAIL(1),WALLS
#define SMOOTH LESS,NO_OUTLINES
#define SELDOM {P_SELDOM,0,4,1}                                 /* see cheaper.h */
#define PLUS NEAR,DETAIL(.7),WALLS,SIZE(90),FIRST,SELDOM
static const p_look p_levels[] = { {"Original",{{0}}}, {"Smooth",{SMOOTH}}, {"Smooth+",{PLUS}} };
enum { P_LEVELS = sizeof p_levels / sizeof *p_levels };

/* ---------------------------------------------------------------- changing the preset */
static struct { uint8_t *part; int at, size; uint32_t was, now; uint64_t handle; } p_kept[32]; static int p_nkept, p_filter, p_search = 1; static const p_look *p_on;
static double p_clock(int id) { struct timespec t; clock_gettime(id, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static uint8_t *p_preset(void) { uint64_t b = (uint64_t)IMG, t = call_guest(b + 0x36a1b10, 0, 0, 0, 0); return t ? (uint8_t *)call_guest(b + 0x36a3a30, t, 0, 0, 0) : 0; }
static uint8_t *p_part(uint8_t *q, int part) {
    if (part == P_DECALS || part == P_LIGHTS) { uint8_t *c = *(uint8_t **)(q + P_CULL); return c ? *(uint8_t **)(c + (part == P_DECALS ? 0x20 : 0x28)) : 0; }
    return part >= P_RES ? *(uint8_t **)(q + part) : 0;
}
static uint32_t p_read(const uint8_t *a, int size) { return size == 1 ? *a : *(const uint32_t *)a; }
static void p_write(uint8_t *a, int size, uint32_t v) { if (size == 1) *a = v; else *(uint32_t *)a = v; }
static uint32_t p_bits(const p_change *k) { float f = k->value; uint32_t u; if (k->size != -4) return (uint32_t)(int)k->value; memcpy(&u, &f, 4); return u; }
static void p_undo(void) {                                      /* a value the game has changed in the meantime is the game's */
    for (int i = p_nkept; i--;) { uint8_t *a = p_kept[i].part + p_kept[i].at; if (p_read(a, p_kept[i].size) == p_kept[i].now) p_write(a, p_kept[i].size, p_kept[i].was); call_guest((uint64_t)IMG + 0x6771e0, p_kept[i].handle, 0, 0, 0); }
    p_nkept = 0;
}
static int p_main_tid;
/* numbers every shader sees, set by the game once at its start: how strongly the cracks in the rock are drawn, apart from the outlines of things */
static const char *const p_shader[] = { "_OutlinesCracksIntensity", "_OutlinesWidth" }; enum { P_NSHADER = sizeof p_shader / sizeof *p_shader }; static float p_shader_was[P_NSHADER]; static int p_shader_id[P_NSHADER], p_shader_ours[P_NSHADER];
static float p_shader_get(int i) { if (!p_shader_id[i]) { uint64_t s = ({ uint64_t r = 0; for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, "il2cpp_string_new")) r = call_guest((uint64_t)IMG + e->rva, (uint64_t)p_shader[i], 0, 0, 0); r; }); p_shader_id[i] = (int)call_guest((uint64_t)IMG + 0x4a29220, s, 0, 0, 0); } call_guest((uint64_t)IMG + 0x4a2a430, p_shader_id[i], 0, 0, 0); return rt_current()->v[0].f[0]; }
static void p_shader_set(int i, float v) { rt_current()->v[1].f[0] = v; call_guest((uint64_t)IMG + 0x4a29f00, p_shader_id[i], 0, 0, 0); }
/* Android gives the game's main thread no more right to a core than any background thread, and moves it around. With P_THREADS it goes first and has the fastest core
 * to itself among the game's threads; then sound (-16, set elsewhere), the engine's render thread and its helpers. New threads inherit both from the one that
 * makes them, so p_room() looks again every few seconds. 0 puts back what the engine had. */
static volatile int p_first; static void p_threads(void) {
    static int was; int first = p_first; if (!first && !was) return; DIR *d = opendir("/proc/self/task"); if (!d) return; int fast = sysconf(_SC_NPROCESSORS_CONF) - 1;
    for (struct dirent *e; (e = readdir(d));) {
        int t = atoi(e->d_name), f; if (t <= 0) continue; char p[60], n[20] = ""; snprintf(p, sizeof p, "/proc/self/task/%d/comm", t); if ((f = open(p, O_RDONLY | O_CLOEXEC)) < 0) continue; if (read(f, n, 15) < 0) *n = 0; close(f);
        int main = t == p_main_tid, draw = !strncmp(n, "UnityGfxDevice", 14), job = !strncmp(n, "Job.Worker", 10), want = !first ? draw ? -2 : 0 : main ? -20 : draw ? -10 : -4, has = getpriority(PRIO_PROCESS, t);
        if (main || draw || job ? has != want : has == -20) setpriority(PRIO_PROCESS, t, main || draw || job ? want : 0);
        cpu_set_t s, to; if (sched_getaffinity(t, sizeof s, &s)) continue; to = s;
        if (main) { CPU_ZERO(&to); for (int i = first ? fast : 3; i <= fast; i++) CPU_SET(i, &to); } else if (!first) CPU_SET(fast, &to); else { CPU_CLR(fast, &to); if (!CPU_COUNT(&to)) for (int i = 3; i < fast; i++) CPU_SET(i, &to); }
        if (!CPU_EQUAL(&s, &to)) sched_setaffinity(t, sizeof to, &to);
    }
    closedir(d); was = first;
}
/* The main camera's effects, one bit each: 1 smoothing of edges, 2 the game's sharpening. The game takes both away with FSR. But FSR is made for a picture with smooth
 * edges and sharpens by itself: without the smoothing it draws every step of an edge twice as hard. P_EFFECTS adds bits after the game has set its own. */
void ahead_want(int on); void wake_want(int us); static volatile int p_faster = 1;
#include "walls.h"
#include "holes.h"
static int p_effects; static uint8_t *p_camera(void) { return (uint8_t *)call_guest((uint64_t)IMG + 0x33f4d30, 0, 0, 0, 0); }
static void p_effects_on(void) {
    uint8_t *c = p_effects ? p_camera() : 0; if (!c || !*(uint64_t *)(c + 0x10)) return; uint32_t *f = (uint32_t *)(c + 0x28);      /* 0x10: the engine's side, gone when the camera is */
    if ((*f & p_effects) != p_effects) { *f |= p_effects; call_guest((uint64_t)IMG + 0x33fb9f0, (uint64_t)c, 0, 0, 0); }
}
static int p_apply(const p_look *l) {
    uint8_t *q = p_preset(); if (!q) return 0;
    int had = p_nkept, filter = -1, search = 1, first = 0, effects = 0, seldom = 0; float walls = 0, small = 0; int ahead = 1, wake = 60, quick = 1; p_undo(); for (int i = 0; i < P_NSHADER; i++) if (p_shader_ours[i]) p_shader_set(i, p_shader_was[i]), p_shader_ours[i] = 0;
    for (const p_change *k = l->c; k->size; k++) {
        if (k->part == P_FILTER) { filter = k->value; continue; } if (k->part == P_SEARCH) { search = k->value; continue; } if (k->part == P_THREADS) { first = k->value; continue; } if (k->part == P_EFFECTS) { effects = k->value; continue; } if (k->part == P_SELDOM) { seldom = k->value; continue; } if (k->part == P_AHEAD) { ahead = k->value; continue; } if (k->part == P_WAKE) { wake = k->value; continue; } if (k->part == P_FASTER) { quick = k->value; continue; } if (k->part == P_WALLS) { if (k->at) small = k->value; else walls = k->value; continue; }
        if (k->part == P_SHADER) { int i = k->at; if (!p_shader_ours[i]) p_shader_was[i] = p_shader_get(i); p_shader_ours[i] = 1; p_shader_set(i, k->value); fprintf(stderr, "picture: %s was %g, now %g\n", p_shader[i], p_shader_was[i], p_shader_get(i)); continue; }
        uint8_t *part = p_part(q, k->part); if (!part) continue;
        int i = p_nkept++; p_kept[i].part = part; p_kept[i].at = k->at; p_kept[i].size = k->size; p_kept[i].was = p_read(part + k->at, k->size); p_kept[i].now = p_bits(k);
        p_kept[i].handle = call_guest((uint64_t)IMG + 0x6770f0, (uint64_t)part, 0, 0, 0);      /* the game may drop it for a new one: keep it until it has its own value back */
        p_write(part + k->at, k->size, p_kept[i].now);
    }
    if (had || p_nkept) call_guest((uint64_t)IMG + 0x36a3470, 0, 0, 0, 0);       /* the camera sets its own bits anew */
    p_effects = effects; p_effects_on();
    if (filter != p_filter && &engine_filtering && engine_filtering) { engine_filtering(filter, filter); p_filter = filter; }
    if (search != p_search && engine_lookup) { engine_lookup(search); p_search = search; }
    walls_want(walls, small); ahead_want(ahead); wake_want(wake); p_faster = quick; host_seldom = seldom; p_first = first; p_on = l; return 1;
}
static int p_intact(void) {                                     /* the game replaces the parts when the player changes a setting */
    if (!p_on->c[0].size) return 1;                             /* Original: leave the game alone */
    uint8_t *q = p_preset(); if (!q) return 1;
    int i = 0; for (const p_change *k = p_on->c; k->size; k++) {
        if (k->part < P_RES) continue; uint8_t *part = p_part(q, k->part); if (!part) continue;
        if (i >= p_nkept || p_kept[i].part != part || p_read(part + k->at, k->size) != p_kept[i].now) return 0; i++;
    }
    return 1;
}

/* ---------------------------------------------------------------- the log: the main thread hands over numbers, another one reads the rest and writes */
typedef struct { char what[40]; double from, seconds, main_ms, system_ms, cpu_other; int frames; float p50, p95, p99, worst; long faults, waits, pushed; } p_record;
static p_record p_box[16]; static uint32_t p_in, p_out;
static long p_number(const char *file, int which) {             /* the <which>th number in a small file, -1 if we may not read it */
    char b[200]; int f = open(file, O_RDONLY | O_CLOEXEC); if (f < 0) return -1; int n = read(f, b, sizeof b - 1); close(f); if (n <= 0) return -1; b[n] = 0;
    char *s = b, *e; long v = -1; for (int i = 0; i <= which; i++) { v = strtol(s, &e, 10); if (e == s) return -1; s = e; } return v;
}
static void *p_writer(void *x) {
    pthread_setname_np(pthread_self(), "PictureLog"); setpriority(PRIO_PROCESS, gettid(), 10);
    char p[600]; snprintf(p, sizeof p, "%s/performance.txt", game_dir); FILE *f = fopen(p, "a"); if (!f) return 0;
    if (ftell(f) > 4 << 20) { fclose(f); if (!(f = fopen(p, "w"))) return 0; } setvbuf(f, 0, _IOLBF, 0);
    time_t t = time(0); char when[40]; strftime(when, sizeof when, "%F %T", localtime(&t)); fprintf(f, "\n== started %s, build " __DATE__ " " __TIME__ "\n", when);
    void *lib = dlopen("libandroid.so", RTLD_NOW), *(*get)(void) = lib ? (void *(*)(void))dlsym(lib, "AThermal_acquireManager") : 0; float (*headroom)(void *, int) = lib ? (float (*)(void *, int))dlsym(lib, "AThermal_getThermalHeadroom") : 0; int (*status)(void *) = lib ? (int (*)(void *))dlsym(lib, "AThermal_getCurrentThermalStatus") : 0; void *thermal = get ? get() : 0;
    static const char *const G = "/sys/class/kgsl/kgsl-3d0/"; char g[3][80]; snprintf(g[0], 80, "%sgpubusy", G); snprintf(g[1], 80, "%sgpuclk", G); snprintf(g[2], 80, "%stemp", G);
    int cpus = sysconf(_SC_NPROCESSORS_CONF); if (cpus > 16) cpus = 16; double busy = 0, clock = 0; int nb = 0, nc = 0; unsigned long dry0 = 0, late0 = 0, fix0 = 0; double asked = 0, warm = -1; int low = -1;
    for (;;) {
        usleep(250000); long a = p_number(g[0], 0), b = p_number(g[0], 1), c = p_number(g[1], 0); if (b > 0) busy += (double)a / b, nb++; if (c > 0) clock += c / 1e6, nc++;
        uint32_t in = __atomic_load_n(&p_in, __ATOMIC_ACQUIRE); if (p_out == in) continue;
        double now = p_clock(CLOCK_MONOTONIC); if (thermal && headroom && now - asked > 9) { warm = headroom(thermal, 0); asked = now; }
        unsigned long dry = 0, late = 0, fix = host_fixups(); int aim = 0; if (sound_state) sound_state(&dry, &late, &aim, &low);
        for (; p_out != in; p_out++) {
            p_record *r = &p_box[p_out % 16]; int n = r->frames ? r->frames : 1;
            fprintf(f, "%.1f %-24s fps %5.1f  ms: middle %.1f 95%% %.1f 99%% %.1f worst %.1f  main %.2f system %.2f  per frame: faults %.1f waits %.1f pushed off %.1f", r->from, r->what, r->frames / r->seconds, r->p50, r->p95, r->p99, r->worst, r->main_ms, r->system_ms, (double)r->faults / n, (double)r->waits / n, (double)r->pushed / n);
            fprintf(f, "  gpu %.0f%% %.0f MHz %ld C  cpu MHz", nb ? busy / nb * 100 : -1, nc ? clock / nc : -1, p_number(g[2], 0) / 1000);
            for (int i = 0; i < cpus; i++) { char q[80]; snprintf(q, sizeof q, "/sys/devices/system/cpu/cpu%d/cpufreq/scaling_cur_freq", i); fprintf(f, " %ld", p_number(q, 0) / 1000); }
            fprintf(f, "  heat %d %.2f  sound: gaps %lu late %lu reserve %d lowest %d  unaligned/s %.0f\n", thermal && status ? status(thermal) : -1, warm, dry - dry0, late - late0, aim, low, (fix - fix0) / r->seconds);
            busy = clock = 0; nb = nc = 0; dry0 = dry; late0 = late; fix0 = fix;
        }
    }
}
static int p_up(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
static struct { double from, cpu; struct rusage use; float ms[1024]; int n; } p_window;
static void p_begin(double now) { p_window.from = now; p_window.cpu = p_clock(CLOCK_THREAD_CPUTIME_ID); getrusage(RUSAGE_THREAD, &p_window.use); p_window.n = 0; }
static void p_end(double now, const char *what) {
    int n = p_window.n; if (!n || __atomic_load_n(&p_in, __ATOMIC_RELAXED) - __atomic_load_n(&p_out, __ATOMIC_RELAXED) >= 15) return;
    p_record *r = &p_box[p_in % 16]; struct rusage u, *o = &p_window.use; getrusage(RUSAGE_THREAD, &u); int m = n < 1024 ? n : 1024; qsort(p_window.ms, m, 4, p_up);
    snprintf(r->what, sizeof r->what, "%s", what); r->from = p_window.from; r->seconds = now - p_window.from; r->frames = n; r->main_ms = (p_clock(CLOCK_THREAD_CPUTIME_ID) - p_window.cpu) / n * 1e3;
    r->system_ms = ((u.ru_stime.tv_sec - o->ru_stime.tv_sec) * 1e3 + (u.ru_stime.tv_usec - o->ru_stime.tv_usec) / 1e3) / n;
    r->p50 = p_window.ms[m / 2]; r->p95 = p_window.ms[m * 95 / 100]; r->p99 = p_window.ms[m * 99 / 100]; r->worst = p_window.ms[m - 1];
    r->faults = u.ru_minflt - o->ru_minflt; r->waits = u.ru_nvcsw - o->ru_nvcsw; r->pushed = u.ru_nivcsw - o->ru_nivcsw; __atomic_store_n(&p_in, p_in + 1, __ATOMIC_RELEASE);
}

/* ---------------------------------------------------------------- every frame */
static int p_level = -1; static double p_next; static float p_fps;
void picture_set(int level) { if (level >= 0 && level < P_LEVELS) { p_level = level; p_next = 0; } }
int picture_text(char *to, int size) { return snprintf(to, size, "picture=%d\npicture_fps=%.0f\n", p_level < 0 ? 0 : p_level, p_fps); }
static int p_log(void) { static int on; pthread_t t; if (!on && !pthread_create(&t, 0, p_writer, 0)) { pthread_detach(t); on = 1; } return on; }
/* Room for Android. Loading leaves a few hundred MB free and 2-3 GB of old file contents in the system's cache. Android then takes the device for full and kills
 * the home screen, the keyboard, the second screen's app and others, which start again at once: ten times a second, for a minute or more, at a quarter of the frame
 * rate. Asking for memory makes the system drop the old contents; everything is given back right away and stays free. Small steps, so nobody waits for long. */
static void p_meminfo(long *left, long *cache, long *can) { char l[120]; FILE *f = fopen("/proc/meminfo", "r"); *left = *cache = *can = 0; if (!f) return; while (fgets(l, sizeof l, f)) if (sscanf(l, "MemFree: %ld", left) != 1 && sscanf(l, "MemAvailable: %ld", can) != 1) sscanf(l, "Cached: %ld", cache); fclose(f); *left /= 1024; *cache /= 1024; *can /= 1024; }
void host_untrap(void);
static void *p_room(void *x) {                                  /* also keeps the threads in order */
    enum { STEP = 8, MOST = 704 }; static void *part[MOST / STEP]; pthread_setname_np(pthread_self(), "Room"); setpriority(PRIO_PROCESS, gettid(), 5); long left, cache, can; int calm = 0, off = getenv("CAIRN_ROOM") && !atoi(getenv("CAIRN_ROOM")), seen = -1;
    for (int i = 0;; i++, sleep(1)) {
        if (p_first != seen || i % 5 == 0) seen = p_first, p_threads(); host_untrap(); if (off || i % 3) continue;
        p_meminfo(&left, &cache, &can); if (calm > 0) { calm -= 3; continue; } if (left > 380 || cache < 1200 || can < 2000) continue;
        double from = p_clock(CLOCK_MONOTONIC); int n = 0; long was = left;
        while (n < MOST / STEP && can > 1500) { void *m = mmap(0, STEP << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0); if (m == MAP_FAILED) break; part[n++] = m; usleep(4000); if (!(n & 7)) p_meminfo(&left, &cache, &can); }
        for (int i = 0; i < n; i++) munmap(part[i], STEP << 20), usleep(1000);
        p_meminfo(&left, &cache, &can); fprintf(stderr, "room: asked for %d MB in %.1f s, free %ld -> %ld MB, cache %ld\n", n * STEP, p_clock(CLOCK_MONOTONIC) - from, was, left, cache); calm = 9;
    }
    return x;
}
static void picture_tick(void) {
    static double before, second; static int frames, logging; double now = p_clock(CLOCK_MONOTONIC);
    walls_tick(); if (h_loaded) h_loaded = 0, holes_soon(now); holes_tick(now);
    if (p_level < 0) {
        const char *e = getenv("CAIRN_PICTURE"); p_level = e ? atoi(e) : P_LEVELS - 1; if (p_level < 0 || p_level >= P_LEVELS) p_level = P_LEVELS - 1; p_on = &p_levels[0]; p_filter = -1; p_next = now + 2;
        logging = (e = getenv("CAIRN_LOG")) && atoi(e) && p_log();
        p_main_tid = gettid(); second = before = now; pthread_t t; if (!pthread_create(&t, 0, p_room, 0)) pthread_detach(t); p_begin(now); return;
    }
    if (p_window.n < 1024) p_window.ms[p_window.n] = (now - before) * 1e3; p_window.n++; before = now; frames++;
    if (now - second >= 1) { p_fps = frames / (now - second); second = now; frames = 0; }
    if (now >= p_next) { p_next = now + 1; if (p_on != &p_levels[p_level] || !p_intact()) { if (logging) p_end(now, p_on->name); p_apply(&p_levels[p_level]); p_begin(now); } else p_effects_on(); }
    if (now - p_window.from >= 5) { if (logging) p_end(now, p_on->name); p_begin(now); }
}
