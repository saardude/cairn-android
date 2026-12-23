/* Windows' sound output (WASAPI) as far as the game's sound library uses it, on top of Android's AAudio. One device, stereo, 48 kHz, float.
 * The library fills a ring buffer; AAudio's callback empties it and signals the library's event every 10 ms, as Windows would.
 * Objects are COM interfaces: a pointer to a table of guest-callable functions, which are Windows functions like all others here. */
#include <aaudio/AAudio.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <semaphore.h>
#include <time.h>
#include "shims.h"
enum { RATE = 48000, CHANNELS = 2, PERIOD = RATE / 100, FRAME = 4 * CHANNELS };
enum { S_OK_ = 0, NOT_IMPL = 0x80004001, NO_INTERFACE = 0x80004002, NOT_INIT = 0x88890001, UNSUPPORTED = 0x88890008, TOO_LARGE = 0x88890006, ELEMENT_NOT_FOUND = 0x80070490, NO_DEVICE = 0x88890004 };
typedef struct { u32 a; u16 b, c; u8 d[8]; } guid;
static const guid ENUMERATOR = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } }, CLIENT = { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } },
    CLIENT2 = { 0x726778CD, 0xF60A, 0x4EDA, { 0x82, 0xDE, 0xE4, 0x76, 0x10, 0xCD, 0x78, 0xAA } }, RENDER = { 0xF294ACFC, 0x3146, 0x4483, { 0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2 } },
    UNKNOWN = { 0, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } }, FRIENDLY = { 0xA45C254E, 0xDF1C, 0x4EFD, { 0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0 } },
    FORMAT = { 0xF19F064D, 0x082C, 0x4E27, { 0xBC, 0x73, 0x68, 0x82, 0xA1, 0xBB, 0x8E, 0x4C } }, PHYSICAL = { 0x1DA5D803, 0xD492, 0x4EDD, { 0x8C, 0x23, 0xE0, 0xC0, 0xFF, 0xEE, 0x7F, 0x0E } };
static int same(const void *p, const guid *g) { return !memcmp(p, g, 16); }
static void show(const char *what, const guid *g) { fprintf(stderr, "sound: %s %08x-%04x-%04x is not offered\n", what, g->a, g->b, g->c); }

typedef struct {
    u64 *vtable, *render;                                       /* the client; &render is its IAudioRenderClient */
    AAudioStream *stream; void *event; u8 *ring, *scratch; u32 frames, asked, since; int refs, running;
    u64 written, played;                                        /* frames, ever growing */
    unsigned long dry; pthread_mutex_t lock;
    float tail[CHANNELS]; u32 rise;                             /* the last sample played, and how far the sound has come back after a gap */
    int32_t late, room;                                         /* times Android itself was late, and the buffer it has because of that */
    u32 held; unsigned long dry_seen; double calm;              /* part of the ring kept empty as long as the sound does not run dry */
} client;
/* The ring is larger than what is normally filled: more in reserve is a longer delay. After running dry the library may fill one more round, until it has
 * been quiet for a while. */
static u32 spare, spare_step = 1024; void sound_reserve(int rounds, int frames) { spare = rounds * frames; spare_step = frames; }
static double clock_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static u32 least = ~0u; static unsigned long all_dry, all_late; static client *newest;

static u64 *enumerator, *collection, *device, *properties;      /* objects without state: each is just its table pointer */
static u64 *client_table, *render_table;

/* ---------------------------------------------------------------- AAudio */
static float loudest; static unsigned long calls;
/* A gap is a click on both sides if the sound just stops: let it die away within 5 ms and come back within 4 */
enum { RISE = RATE / 250 };
static void soften(client *k, float *out, u32 m, u32 n) {
    for (u32 i = 0; i < m && k->rise < RISE; i++, k->rise++) for (int j = 0; j < CHANNELS; j++) out[i * CHANNELS + j] *= (float)k->rise / RISE;
    if (m) for (int j = 0; j < CHANNELS; j++) k->tail[j] = out[(m - 1) * CHANNELS + j];
    if (m < n) k->rise = 0;
    for (u32 i = m; i < n; i++) for (int j = 0; j < CHANNELS; j++) { float v = k->tail[j] * .98f; out[i * CHANNELS + j] = k->tail[j] = v > 1e-5f || v < -1e-5f ? v : 0; }
}
static aaudio_data_callback_result_t feed(AAudioStream *s, void *x, void *out, int32_t n) {     /* on Android's sound thread: no guest code here */
    client *k = x; u64 have = __atomic_load_n(&k->written, __ATOMIC_ACQUIRE) - k->played; u32 m = have < (u64)n ? have : n, at = k->played % k->frames, first = m < k->frames - at ? m : k->frames - at;
    memcpy(out, k->ring + at * FRAME, first * FRAME); memcpy((u8 *)out + first * FRAME, k->ring, (m - first) * FRAME); if (k->written && have < least) least = have;
    soften(k, out, m, n); if (m < (u32)n && k->written) { __atomic_fetch_add(&k->dry, 1, __ATOMIC_RELAXED); all_dry++; }
    int32_t late = AAudioStream_getXRunCount(s);
    if (late > k->late) {                                       /* Android asked for this too late: give it one burst more, up to 40 ms */
        all_late += late - k->late; k->late = late; int32_t more = AAudioStream_getBufferSizeInFrames(s) + AAudioStream_getFramesPerBurst(s);
        if (more <= RATE / 25 && AAudioStream_setBufferSizeInFrames(s, more) > 0) k->room = more;
    }
    for (u32 i = 0; i < m * CHANNELS; i += 7) { float v = ((float *)out)[i]; if (v < 0) v = -v; if (v > loudest) loudest = v; } calls++;
    __atomic_store_n(&k->played, k->played + m, __ATOMIC_RELEASE);
    for (k->since += n; k->since >= PERIOD; k->since -= PERIOD) if (k->event) event_set(k->event);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static int open_stream(client *k);
static void *reopen(void *x) {                                  /* headphones plugged in or out: Android ends the stream, a new one goes to the new place */
    client *k = x; pthread_mutex_lock(&k->lock);
    if (k->stream) { AAudioStream_close(k->stream); k->stream = 0; if (open_stream(k) && k->running) AAudioStream_requestStart(k->stream); }
    pthread_mutex_unlock(&k->lock); return 0;
}
static void broken(AAudioStream *s, void *x, aaudio_result_t e) { fprintf(stderr, "sound: output ended (%s), opening it again\n", AAudio_convertResultToText(e)); pthread_t t; pthread_create(&t, 0, reopen, x); pthread_detach(t); }
static int open_stream(client *k) {
    AAudioStreamBuilder *b; if (AAudio_createStreamBuilder(&b)) return 0;
    AAudioStreamBuilder_setSampleRate(b, RATE); AAudioStreamBuilder_setChannelCount(b, CHANNELS); AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY); AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setDataCallback(b, feed, k); AAudioStreamBuilder_setErrorCallback(b, broken, k);
    aaudio_result_t e = AAudioStreamBuilder_openStream(b, &k->stream); AAudioStreamBuilder_delete(b);
    if (e) { fprintf(stderr, "sound: no output: %s\n", AAudio_convertResultToText(e)); k->stream = 0; return 0; }
    int32_t burst = AAudioStream_getFramesPerBurst(k->stream); int32_t room = burst * 2 > PERIOD ? burst * 2 : PERIOD; AAudioStream_setBufferSizeInFrames(k->stream, k->room > room ? k->room : room); k->late = 0;
    fprintf(stderr, "sound: output open, %d Hz, %d channels, %d frames at a time, library buffer %u frames\n", AAudioStream_getSampleRate(k->stream), AAudioStream_getChannelCount(k->stream), burst, k->frames); return 1;
}
static void *watch(void *x) { (void)x; for (unsigned long was = 0;; was = all_dry) { sleep(5); fprintf(stderr, "sound, last 5 s: %lu callbacks, loudest %.3f, ran dry %lu times\n", calls, loudest, all_dry - was); calls = 0; loudest = 0; } }

/* ---------------------------------------------------------------- the interfaces */
static u64 *table(int n, const char *const *names) {
    u64 *t = calloc(24, 8), none = shim_find("com_missing"); for (int i = 0; i < 24; i++) t[i] = none;
    for (int i = 0; i < n; i++) if (names[i]) t[i] = shim_find(names[i]);
    return t;
}
#define TABLE(...) table(sizeof (const char *[]){ __VA_ARGS__ } / 8, (const char *const[]){ __VA_ARGS__ })
static void make_tables(void) {
    enumerator = TABLE("com_query", "com_keep", "com_keep", "com_endpoints", "com_default", "com_device", "com_ok", "com_ok");
    collection = TABLE("com_query", "com_keep", "com_keep", "com_count", "com_item");
    device = TABLE("com_query", "com_keep", "com_keep", "com_activate", "com_store", "com_id", "com_state");
    properties = TABLE("com_query", "com_keep", "com_keep", 0, 0, "com_value");
    client_table = TABLE("com_query", "au_add", "au_release", "au_init", "au_size", "au_latency", "au_padding", "au_supported", "au_mix", "au_period", "au_start", "au_stop", "au_reset", "au_event", "au_service", "au_offload", "com_ok", "au_limits");
    render_table = TABLE("com_query", "com_keep", "com_keep", "au_get", "au_put");
}
W(com_missing) { fprintf(stderr, "sound: a method that is not written yet was called on %p\n", P(0)); RET(NOT_IMPL); }
W(com_query) { if (same(P(1), &UNKNOWN) || (*(u64 **)P(0) == enumerator && same(P(1), &ENUMERATOR)) || (*(u64 **)P(0) == client_table && (same(P(1), &CLIENT) || same(P(1), &CLIENT2)))) { if (*(u64 **)P(0) == client_table) __atomic_fetch_add(&((client *)P(0))->refs, 1, __ATOMIC_SEQ_CST); *(u64 *)P(2) = A(0); RET(S_OK_); }
    show("interface", P(1)); *(u64 *)P(2) = 0; RET(NO_INTERFACE); }
ALWAYS(com_keep, 1) ALWAYS(com_ok, S_OK_)
W(com_endpoints) { if (A32(1) == 1) { *(u64 *)P(3) = 0; RET(ELEMENT_NOT_FOUND); } *(u64 *)P(3) = (u64)&collection; RET(S_OK_); }
W(com_default) { if (A32(1) == 1) { *(u64 *)P(3) = 0; RET(ELEMENT_NOT_FOUND); } *(u64 *)P(3) = (u64)&device; RET(S_OK_); }        /* there is no microphone */
W(com_device) { *(u64 *)P(2) = (u64)&device; RET(S_OK_); }
W(com_count) { *(u32 *)P(1) = 1; RET(S_OK_); } W(com_item) { if (A32(1)) RET(0x80070057); *(u64 *)P(2) = (u64)&device; RET(S_OK_); }
static u64 text(const char *s) { int n = strlen(s) + 1; u16 *w = heap_new(n * 2, 0); for (int i = 0; i < n; i++) w[i] = s[i]; return (u64)w; }
W(com_id) { *(u64 *)P(1) = text("{0.0.0.00000000}.{6f1c6f1e-0f0c-4a0b-8d53-616e64726f69}"); RET(S_OK_); } W(com_state) { *(u32 *)P(1) = 1; RET(S_OK_); }
W(com_store) { *(u64 *)P(2) = (u64)&properties; RET(S_OK_); }
static void mix_format(u16 *f);
W(com_value) {                                                  /* PROPVARIANT: type at 0, value at 8 */
    u8 *v = P(2); memset(v, 0, 24); u32 pid = *(u32 *)((u8 *)P(1) + 16);
    if (same(P(1), &FRIENDLY)) { *(u16 *)v = 31; *(u64 *)(v + 8) = text("Android"); } else if (same(P(1), &PHYSICAL) && pid == 3) { *(u16 *)v = 19; *(u32 *)(v + 8) = 3; } else if (same(P(1), &PHYSICAL) && !pid) { *(u16 *)v = 19; *(u32 *)(v + 8) = 1; }
    else if (same(P(1), &FORMAT) && !pid) { u16 *f = heap_new(40, 1); mix_format(f); *(u16 *)v = 65; *(u32 *)(v + 8) = 40; *(u64 *)(v + 16) = (u64)f; }     /* a blob; without it the library never opens the output */
    else show("property", P(1)); RET(S_OK_);
}
W(PropVariantClear) { u8 *v = P(0); if (*(u16 *)v == 31 && *(u64 *)(v + 8)) call_guest(shim_find("CoTaskMemFree"), *(u64 *)(v + 8), 0, 0, 0); if (*(u16 *)v == 65 && *(u64 *)(v + 16)) call_guest(shim_find("CoTaskMemFree"), *(u64 *)(v + 16), 0, 0, 0); memset(v, 0, 24); RET(S_OK_); }
W(CoCreateGuid) { u8 *g = P(0); getrandom(g, 16, 0); g[7] = g[7] & 15 | 0x40; g[8] = g[8] & 63 | 0x80; RET(S_OK_); }
W(StringFromGUID2) { guid *g = P(0); char b[40]; u16 *o = P(1); int n = snprintf(b, sizeof b, "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", g->a, g->b, g->c, g->d[0], g->d[1], g->d[2], g->d[3], g->d[4], g->d[5], g->d[6], g->d[7]) + 1; if (A32(2) < n) RET(0); for (int i = 0; i < n; i++) o[i] = b[i]; RET(n); }
W(CoCreateInstance) {
    static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, make_tables);
    u64 *out = *(u64 **)(c->r[4] + 0x28); if (same(P(3), &ENUMERATOR)) { *out = (u64)&enumerator; RET(S_OK_); } show("object", P(0)); *out = 0; RET(0x80040154);
}
W(com_activate) {
    u64 *out = P(4); if (!same(P(1), &CLIENT) && !same(P(1), &CLIENT2)) { show("sound client", P(1)); *out = 0; RET(NO_INTERFACE); }
    client *k = calloc(1, sizeof *k); k->vtable = client_table; k->render = render_table; k->refs = 1; pthread_mutex_init(&k->lock, 0); *out = (u64)k; RET(S_OK_);
}
W(au_add) { RET(__atomic_add_fetch(&((client *)P(0))->refs, 1, __ATOMIC_SEQ_CST)); }
W(au_release) {                                                 /* the block itself stays: a late callback may still look at it */
    client *k = P(0); int n = __atomic_sub_fetch(&k->refs, 1, __ATOMIC_SEQ_CST); if (n > 0) RET(n);
    pthread_mutex_lock(&k->lock); AAudioStream *s = k->stream; k->stream = 0; k->running = 0; pthread_mutex_unlock(&k->lock); if (s) { AAudioStream_requestStop(s); AAudioStream_close(s); } RET(0);
}
static int fits(const u16 *f) { return f && f[1] == CHANNELS && *(u32 *)(f + 2) == RATE && f[7] == 32 && (f[0] == 3 || (f[0] == 0xfffe && *(u32 *)(f + 12) == 3)); }     /* WAVEFORMATEX(TENSIBLE), 32-bit float */
static void mix_format(u16 *f) {
    static const u8 is_float[16] = { 3, 0, 0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71 };
    f[0] = 0xfffe; f[1] = CHANNELS; *(u32 *)(f + 2) = RATE; *(u32 *)(f + 4) = RATE * FRAME; f[6] = FRAME; f[7] = 32; f[8] = 22; f[9] = 32; *(u32 *)(f + 10) = 3; memcpy(f + 12, is_float, 16);
}
W(au_mix) { u16 *f = heap_new(40, 1); mix_format(f); *(u64 *)P(1) = (u64)f; RET(S_OK_); }
W(au_supported) { u16 *f = P(2); if (fits(f)) { if (P(3)) *(u64 *)P(3) = 0; RET(S_OK_); } fprintf(stderr, "sound: format %x with %u channels, %u Hz, %u bits is not offered\n", f[0], f[1], *(u32 *)(f + 2), f[7]); if (!P(3)) RET(UNSUPPORTED); u16 *o = heap_new(40, 1); mix_format(o); *(u64 *)P(3) = (u64)o; RET(1); }
W(au_init) {
    client *k = P(0); u16 *f = P(5); u64 hns = A(3); if (!fits(f)) { fprintf(stderr, "sound: asked for format %x, %u channels, %u Hz, %u bits\n", f[0], f[1], *(u32 *)(f + 2), f[7]); RET(UNSUPPORTED); }
    u32 n = (hns * RATE + 9999999) / 10000000; if (n < PERIOD * 3) n = PERIOD * 3; k->frames = n; k->held = spare && n > spare + PERIOD * 3 ? spare : 0; k->rise = RISE; newest = k; k->ring = calloc(n, FRAME); k->scratch = calloc(n, FRAME);
    fprintf(stderr, "sound: library asks for mode %u, flags %x, %.1f ms\n", A32(1), A32(2), hns / 1e4); if (!open_stream(k)) RET(NO_DEVICE);
    if (getenv("SOUND_LOG")) { pthread_t t; pthread_create(&t, 0, watch, k); pthread_detach(t); } RET(S_OK_);
}
W(au_size) { *(u32 *)P(1) = ((client *)P(0))->frames; RET(S_OK_); } W(au_latency) { *(u64 *)P(1) = 100000; RET(S_OK_); }
static u32 filled(client *k) { return k->written - __atomic_load_n(&k->played, __ATOMIC_ACQUIRE); }
W(au_padding) {
    client *k = P(0); unsigned long dry = k->dry; double now = clock_s(); u32 most = spare && k->frames > spare + PERIOD * 3 ? spare : 0;
    if (dry != k->dry_seen) { k->dry_seen = dry; if (now - k->calm > .5 && k->held) { k->held = k->held > spare_step ? k->held - spare_step : 0; fprintf(stderr, "sound: ran dry, %u ms in reserve from now on\n", (k->frames - k->held) / 48); } k->calm = now; }
    else if (k->held < most && now - k->calm > 120) { k->held += spare_step; if (k->held > most) k->held = most; k->calm = now; }
    u32 n = filled(k) + k->held; *(u32 *)P(1) = n < k->frames ? n : k->frames; RET(S_OK_);
}
/* For the performance log: gaps and late callbacks so far, the reserve aimed at and the least there was since the last question, in ms */
void sound_state(unsigned long *dry, unsigned long *late, int *aim, int *lowest) {
    client *k = newest; *dry = all_dry; *late = all_late; *aim = k ? (k->frames - k->held) / 48 : 0; u32 l = __atomic_exchange_n(&least, ~0u, __ATOMIC_RELAXED); *lowest = l == ~0u ? -1 : l / 48;
}
W(au_period) { if (P(1)) *(u64 *)P(1) = 100000; if (P(2)) *(u64 *)P(2) = 30000; RET(S_OK_); }
W(au_start) { client *k = P(0); pthread_mutex_lock(&k->lock); int e = k->stream ? AAudioStream_requestStart(k->stream) : -1; k->running = !e; pthread_mutex_unlock(&k->lock); fprintf(stderr, "sound: start: %d\n", e); RET(e ? NOT_INIT : S_OK_); }
W(au_stop) { client *k = P(0); pthread_mutex_lock(&k->lock); if (k->stream) AAudioStream_requestPause(k->stream); k->running = 0; pthread_mutex_unlock(&k->lock); RET(S_OK_); }
W(au_reset) { client *k = P(0); if (!k->running) __atomic_store_n(&k->played, k->written, __ATOMIC_RELEASE); RET(S_OK_); }
W(au_event) { ((client *)P(0))->event = P(1); RET(S_OK_); }
W(au_service) { client *k = P(0); if (same(P(1), &RENDER)) { *(u64 *)P(2) = (u64)&k->render; RET(S_OK_); } show("sound service", P(1)); *(u64 *)P(2) = 0; RET(NO_INTERFACE); }
W(au_offload) { *(u32 *)P(2) = 0; RET(S_OK_); } W(au_limits) { *(u64 *)P(3) = 100000; *(u64 *)P(4) = 10000000; RET(S_OK_); }
static client *owner(void *p) { return (client *)((u8 *)p - offsetof(client, render)); }
W(au_get) {                                                     /* a linear block; au_put copies it into the ring */
    client *k = owner(P(0)); u32 n = A32(1); if (n > k->frames - filled(k)) { *(u64 *)P(2) = 0; RET(TOO_LARGE); } k->asked = n; *(u64 *)P(2) = (u64)k->scratch; RET(S_OK_);
}
W(au_put) {
    client *k = owner(P(0)); u32 n = A32(1); if (n > k->asked) RET(0x88890009); if (A32(2) & 2) memset(k->scratch, 0, n * FRAME);
    u32 at = k->written % k->frames, first = n < k->frames - at ? n : k->frames - at; memcpy(k->ring + at * FRAME, k->scratch, first * FRAME); memcpy(k->ring, k->scratch + first * FRAME, (n - first) * FRAME);
    __atomic_store_n(&k->written, k->written + n, __ATOMIC_RELEASE); k->asked = 0; RET(S_OK_);
}

/* ---------------------------------------------------------------- worker threads */
/* The library can share its mixing between threads if the game gives it a function that calls "worker(type, 0)" elsewhere, "count" times (AkJobMgrSettings).
 * On the PC one thread is enough and the game leaves it empty; here one core makes only 55 to 80% of the sound while the player runs. */
enum { WORKERS = 2, ASKED = 256 };
static struct { u64 worker; u32 type; } asked[ASKED]; static u32 asked_in, asked_out; static sem_t asked_n; static pthread_mutex_t asked_lock = PTHREAD_MUTEX_INITIALIZER;
static u64 sound_worker(void *x) {
    pthread_setname_np(pthread_self(), "SoundWorker"); setpriority(PRIO_PROCESS, gettid(), -16);      /* Android's priority for sound, like the library's own thread */
    for (;;) {
        while (sem_wait(&asked_n)) {}
        pthread_mutex_lock(&asked_lock); u64 w = asked[asked_out % ASKED].worker; u32 type = asked[asked_out % ASKED].type; asked_out++; pthread_mutex_unlock(&asked_lock);
        call_guest(w, type, 0, 0, 0);
    }
}
W(sound_ask_workers) {                                          /* (worker, type, count, data); the library never asks for more than the limit per type at once */
    u32 n = A32(2); pthread_mutex_lock(&asked_lock);
    for (u32 i = 0; i < n; i++) { if (asked_in - asked_out == ASKED) { fprintf(stderr, "sound: too many workers asked for\n"); abort(); } asked[asked_in % ASKED].worker = A(0); asked[asked_in % ASKED].type = A32(1); asked_in++; }
    pthread_mutex_unlock(&asked_lock); for (u32 i = 0; i < n; i++) sem_post(&asked_n); RET(0);
}
void sound_share_work(u8 *jobs) {                               /* AkJobMgrSettings: function, 3 limits, slabs, slab size, data */
    int n = getenv("CAIRN_SOUND_WORKERS") ? atoi(getenv("CAIRN_SOUND_WORKERS")) : WORKERS; if (n <= 0 || *(u64 *)jobs) return;
    sem_init(&asked_n, 0, 0); for (int i = 0; i < n; i++) if (!start_thread(sound_worker, 0, 0, 0, 0)) { fprintf(stderr, "sound: no worker thread\n"); if (!i) return; n = i; }
    *(u64 *)jobs = shim_find("sound_ask_workers"); for (int i = 0; i < 3; i++) ((u32 *)(jobs + 8))[i] = n; fprintf(stderr, "sound: %d worker threads\n", n);
}
