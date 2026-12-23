/* Turns the translated GameAssembly.dll into the libil2cpp.so that Unity's Android player loads.
 * Data (image.bin, log.txt) lives in the app's external files folder. */
#include <dlfcn.h>
#include <elf.h>
#include <link.h>
#include <malloc.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>
#include "host_android.h"
#include "bridge.h"
#include "engine_fast.h"
#define EXPORT __attribute__((visibility("default")))
int host_start(const char *image);                              /* host_android.c */

/* ---------------------------------------------------------------- the engine's own system calls that would get in our way */
static struct sigaction engine_action[65];
static int my_sigaction(int s, const struct sigaction *a, struct sigaction *old) {      /* these signals are ours: keep the engine's crash reporter away from them */
    if (s != SIGSEGV && s != SIGBUS && s != SIGILL && s != SIGTRAP && s != SIGURG) return sigaction(s, a, old);
    if (old) *old = engine_action[s]; if (a) engine_action[s] = *a; return 0;
}
static int my_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*f)(void *), void *x) {      /* translated code needs more stack than Unity's threads have */
    pthread_attr_t b; size_t n = 0; if (a) b = *a; else pthread_attr_init(&b);
    pthread_attr_getstacksize(&b, &n); if (n < 16 << 20) pthread_attr_setstacksize(&b, 16 << 20);
    return pthread_create(t, &b, f, x);
}
/* The engine's search for a shader value, answered by find_property() or by the engine itself (see engine_fast.h) */
static int engine_has_slot;
#include "ahead_vk.h"
#include "wakes.h"
void engine_lookup(int ours) { if (engine_has_slot) __atomic_store_n((void **)(engine_base + ENGINE_SLOT), ours ? (void *)find_property : 0, __ATOMIC_RELEASE); }
void (*engine_filtering)(int least, int most);                  /* Texture.SetGlobalAnisotropicFilteringLimits */
static int patch(struct dl_phdr_info *i, size_t n, void *x) {
    if (!i->dlpi_name || !strstr(i->dlpi_name, "libunity.so")) return 0;
    const ElfW(Rela) *r = 0; size_t rn = 0; const ElfW(Sym) *sym = 0; const char *str = 0; int done = 0;
    for (int k = 0; k < i->dlpi_phnum; k++) if (i->dlpi_phdr[k].p_type == PT_DYNAMIC)
        for (const ElfW(Dyn) *d = (void *)(i->dlpi_addr + i->dlpi_phdr[k].p_vaddr); d->d_tag; d++) {
            if (d->d_tag == DT_JMPREL) r = (void *)(i->dlpi_addr + d->d_un.d_ptr); if (d->d_tag == DT_PLTRELSZ) rn = d->d_un.d_val / sizeof *r;
            if (d->d_tag == DT_SYMTAB) sym = (void *)(i->dlpi_addr + d->d_un.d_ptr); if (d->d_tag == DT_STRTAB) str = (void *)(i->dlpi_addr + d->d_un.d_ptr);
        }
    for (size_t k = 0; k < rn; k++) {
        const char *s = str + sym[ELF64_R_SYM(r[k].r_info)].st_name; void *to = !strcmp(s, "sigaction") ? (void *)my_sigaction : !strcmp(s, "pthread_create") ? (void *)my_pthread_create : !strcmp(s, "dlsym") && !(getenv("CAIRN_AHEAD") && !atoi(getenv("CAIRN_AHEAD"))) ? (void *)ah_dlsym : !strcmp(s, "syscall") && !(getenv("CAIRN_WAKE") && !atoi(getenv("CAIRN_WAKE"))) ? (void *)wake_syscall : 0;
        if (!to) continue;
        void **at = (void **)(i->dlpi_addr + r[k].r_offset); uintptr_t p = (uintptr_t)at & ~(uintptr_t)(getpagesize() - 1);
        mprotect((void *)p, getpagesize(), PROT_READ | PROT_WRITE); *at = to; done++;
    }
    for (int k = 0; k < i->dlpi_phnum; k++) if (i->dlpi_phdr[k].p_type == PT_LOAD && i->dlpi_phdr[k].p_flags & PF_X) { engine_base = i->dlpi_addr; engine_lo = engine_base + i->dlpi_phdr[k].p_vaddr; engine_hi = engine_lo + i->dlpi_phdr[k].p_memsz; }
    engine_has_slot = engine_base && *(const int *)(engine_base + ENGINE_FIND) == ENGINE_FIND_WORD; engine_lookup(!getenv("CAIRN_ENGINE_LOOKUP") || atoi(getenv("CAIRN_ENGINE_LOOKUP")));
    fprintf(stderr, "engine at %lx, %d system functions replaced, own search for shader values: %s\n", (long)i->dlpi_addr, done, !engine_has_slot ? "no place for it" : *(void **)(engine_base + ENGINE_SLOT) ? "on" : "off");
    return 1;
}
static char folder[400];
__attribute__((constructor)) static void loaded(void) {
    char name[200] = ""; FILE *f = fopen("/proc/self/cmdline", "r"); if (f) { fread(name, 1, sizeof name - 1, f); fclose(f); }
    name[strcspn(name, ":")] = 0;                               /* the launcher runs the game in a process of its own, "<package>:game" */
    snprintf(folder, sizeof folder, "/sdcard/Android/data/%s/files", name);
    char p[500]; snprintf(p, sizeof p, "%s/log.txt", folder); if (freopen(p, "w", stderr)) { dup2(fileno(stderr), 1); setvbuf(stderr, 0, _IONBF, 0); setvbuf(stdout, 0, _IOLBF, 0); }
    snprintf(p, sizeof p, "%s/env.txt", folder); if ((f = fopen(p, "r"))) { char l[200]; while (fgets(l, sizeof l, f)) { l[strcspn(l, "\r\n")] = 0; if (strchr(l, '=')) putenv(strdup(l)); } fclose(f); }
    verbose = getenv("HOST_VERBOSE") != 0; rt_eh_log = getenv("EH_LOG") != 0; snprintf(game_dir, sizeof game_dir, "%s", folder);
    dl_iterate_phdr(patch, 0);
}

/* ---------------------------------------------------------------- the il2cpp_* functions */
static void start(void) {
    char p[500]; snprintf(p, sizeof p, "%s/image.bin", folder);
    if (!host_start(p)) { fprintf(stderr, "STOP: the game code did not start\n"); _exit(5); }
}
static void *guest_fn_of(uint64_t a) { void *n = native_pointer(a); return n ? n : (void *)a; }
static uint64_t enter(const char *name, uint32_t rva, uint64_t a, uint64_t b, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h, uint64_t i) {
    static pthread_once_t once = PTHREAD_ONCE_INIT; static int ready; if (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) { pthread_once(&once, start); __atomic_store_n(&ready, 1, __ATOMIC_RELEASE); }
    if (verbose) fprintf(stderr, "%s(%llx, %llx, %llx, %llx)\n", name, (long long)a, (long long)b, (long long)d, (long long)e);
    uint64_t x[8] = { a, b, d, e, f, g, h, i };
    return call_guest8((uint64_t)IMG + rva, x);
}
/* Engine functions answered here instead. The game's streaming data is too big for an APK: it lives in the app's external folder,
 * or where CAIRN_STREAMING says. The path has to be shorter than the engine's own, so the launcher makes a short link to the player's folder. */
typedef struct { uint16_t *text; int length; } span;                /* the text belongs to the engine and is freed by C#, so it is changed in place */
static void (*engine_streaming_path)(span *);
static void streaming_path(span *s) {
    engine_streaming_path(s); char p[500]; const char *e = getenv("CAIRN_STREAMING"); int n = e ? snprintf(p, sizeof p, "%s", e) : snprintf(p, sizeof p, "%s/StreamingAssets", folder);
    if (s->length < n || s->text[0] != 'j' || s->text[1] != 'a') { fprintf(stderr, "STOP: unexpected streaming path, %d long\n", s->length); _exit(6); }
    for (int i = 0; i < n; i++) s->text[i] = p[i]; s->length = n;
}
/* Android lists the screen as it was built, upright (1080x1920), which the game turns into odd modes. Offer it proper ones. */
typedef struct { int width, height; uint32_t hz, per; } mode;
static mode modes[] = { { 1280, 720, 60, 1 }, { 1280, 720, 120, 1 }, { 1600, 900, 60, 1 }, { 1600, 900, 120, 1 }, { 1920, 1080, 60, 1 }, { 1920, 1080, 120, 1 } };
static void screen_modes(struct { mode *data; int size, how; } *a) { a->data = modes; a->size = sizeof modes / sizeof *modes; a->how = 2; }      /* 2: C# copies it and does not free it */
static void (*engine_screen_mode)(mode *);
static void screen_mode(mode *m) { engine_screen_mode(m); if (m->height > m->width) { int w = m->width; m->width = m->height; m->height = w; } }
/* "No preference" (-1) means as fast as the screen on Windows, but 30 fps on Android. */
static void (*engine_frame_rate)(int);
static void frame_rate(int n) { const char *e = getenv("CAIRN_FPS"); engine_frame_rate(n > 0 ? n : e ? atoi(e) : 60); }
/* Unity on Android has no rumble command for controllers; the game's C# sends the one for XInput: two levels, 0..1. */
static int64_t (*engine_ioctl)(int, int, void *, int);
static int64_t device_command(int id, int code, void *data, int size) {
    if (code == ('R' << 24 | 'M' << 16 | 'B' << 8 | 'L') && data && size >= 8) { float *f = data; rumble_set(0, f[0], f[1]); return 1; }
    return engine_ioctl(id, code, data, size);
}
static void *instead(const char *name, void *fn) {
#define IS(n) !strncmp(name, n, sizeof n - 1)                   /* the engine may add the parameter list */
    if (IS("UnityEngine.Application::get_streamingAssetsPath_Injected")) { engine_streaming_path = fn; return streaming_path; }
    if (IS("UnityEngineInternal.Input.NativeInputSystem::IOCTL")) { engine_ioctl = fn; return device_command; }
    if (IS("UnityEngine.Screen::get_resolutions_Injected")) return screen_modes;
    if (IS("UnityEngine.Texture::SetGlobalAnisotropicFilteringLimits")) { engine_filtering = fn; return fn; }
    if (IS("UnityEngine.Application::set_targetFrameRate")) { engine_frame_rate = fn; return frame_rate; }
    if (IS("UnityEngine.Screen::get_currentResolution_Injected")) { engine_screen_mode = fn; return screen_mode; }
    return fn;
}
#include "cheaper.h"
#define PLAIN(n, rva) EXPORT uint64_t n(uint64_t a, uint64_t b, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h, uint64_t i) { uint64_t r; if (quick(rva, a, b, d, &r)) return r; return enter(#n, rva, a, b, d, e, f, g, h, i); }
#define ADD_ICALL(n, rva) EXPORT void n(const char *name, void *fn) { enter(#n, rva, (uint64_t)name, native_register(name, instead(name, fn)), 0, 0, 0, 0, 0, 0); }
#define RESOLVE_ICALL(n, rva) EXPORT void *n(const char *name) { return guest_fn_of(enter(#n, rva, (uint64_t)name, 0, 0, 0, 0, 0, 0, 0)); }
#define BY_HAND(n, rva) enum { n##_rva = rva };
#include "exports.h"

/* The engine would answer with 8-bit text to a question asked in 16-bit text. Plugins are found in win32_android.c instead. */
EXPORT void il2cpp_set_find_plugin_callback(void *f) { (void)f; }
/* The Android engine looks for a few C# methods that a Windows build of the game does not contain (phone audio, for one). They do nothing. */
EXPORT uint32_t il2cpp_method_get_param_count(uint64_t m) { return m ? il2cpp_method_get_param_count_rva == 0x677460 ? *(uint8_t *)(m + 0x52) : enter("il2cpp_method_get_param_count", il2cpp_method_get_param_count_rva, m, 0, 0, 0, 0, 0, 0, 0) : 0; }
EXPORT uint64_t il2cpp_runtime_invoke(uint64_t m, uint64_t self, uint64_t args, uint64_t *exc) {
    if (m && *(uint64_t *)m - (uint64_t)IMG == 0x4ac4100) { extern void walls_loaded(void); walls_loaded(); }      /* SceneManager.Internal_SceneLoaded */
    if (m) { uint64_t at = *(uint64_t *)m - (uint64_t)IMG; if (at == 0x338a420) ahead_pause(1); else if (at == 0x338a970) ahead_pause(0);      /* BivouacIndoorClipVolume.OnEnable, OnDisable: ahead_vk.h */
        else if (at == 0x4a918e0 && args && *(uint64_t *)args) { const char *k = *(const char **)(*(uint64_t *)*(uint64_t *)args + 0x10); if (k && k[0] == '<' && !strncmp(k, "<FadeRenderers_CR>", 18)) ahead_fading(); } }     /* a coroutine that fades a part of the world */
    if (m && skip_now(m, self)) { if (exc) *exc = 0; return 0; }
    if (m) return enter("il2cpp_runtime_invoke", il2cpp_runtime_invoke_rva, m, self, args, (uint64_t)exc, 0, 0, 0, 0);
    static int told; if (!told++) fprintf(stderr, "note: the engine called a C# method this game does not have\n");
    static uint64_t zeros[16]; if (exc) *exc = 0; return (uint64_t)zeros;     /* unboxed as false or 0 */
}
