/* Changes to Cairn's own code (version 1.1.638). genimage.py's PATCHED lists the functions; orig_f_* is the game's version. */
#define _GNU_SOURCE                                          /* sched_setaffinity, for picture.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x86rt.h"

/* ConfigurationData.VideoSettings.GetDefault(): the settings a new player starts with. The game picks the largest resolution and
 * the highest quality; the port is tuned for 1280x720 on Low. The player can still change it in the game's menu. */
void orig_f_3b7ca30(cpu *restrict c);
void f_3b7ca30(cpu *restrict c) {
    orig_f_3b7ca30(c);
    struct { uint8_t windowed; int32_t width, height, quality; uint8_t custom; int32_t resolution_3d, rock, environment, light; float brightness; int32_t fps, vsync; } *v = (void *)c->r[0];
    const char *e = getenv("CAIRN_PC_DEFAULTS"); if (e) return;
    v->width = 1280; v->height = 720; v->quality = 0;           /* 0 Low, 1 Medium, 2 High; the parts follow it */
    int w, h; if ((e = getenv("CAIRN_SIZE")) && sscanf(e, "%dx%d", &w, &h) == 2) { v->width = w; v->height = h; }       /* chosen in the launcher before the first start */
    if ((e = getenv("CAIRN_QUALITY"))) v->quality = atoi(e);
}

/* ---------------------------------------------------------------- controllers
 * Android's engine reports a controller as "AndroidGameController" and sends all its keys and axes. A Windows build of the game only knows
 * XInput, so the description and every state are rewritten on their way into C#. Events keep their order; the buffer only gets shorter. */
#define CC(a, b, c, d) ((uint32_t)(a) << 24 | (b) << 16 | (c) << 8 | (d))
#pragma pack(push, 1)
typedef struct { uint32_t type; uint16_t size, device; double time; int32_t id; uint32_t format; uint8_t state[]; } state_event;
typedef struct { uint8_t *data; int32_t count, size, capacity; } event_buffer;
typedef struct { uint32_t buttons[7]; float axis[48]; } android_pad;
typedef struct { uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; } xinput_pad;
#pragma pack(pop)

static float clamp(float v, float lo) { return v != v ? 0 : v < lo ? lo : v > 1 ? 1 : v; }
/* Controllers with trigger axes also send a click for each trigger, on the Thor at the very start of the pull and before the first axis value.
 * The click stands in for the axis only on a controller without one; otherwise it reads as a full press followed by a release. */
enum { LEFT_AXIS = 1, RIGHT_AXIS = 2 };
static uint8_t trigger_axes[65536];                             /* by device id */
static void note_axes(uint16_t device, const char *description) {
    const char *q = strstr(description, "motionAxes"); trigger_axes[device] = 0; if (!q || !(q = strchr(q, '['))) return;
    for (q++; *q >= '0' && *q <= '9';) { char *e; long a = strtol(q, &e, 10); trigger_axes[device] |= a == 17 || a == 23 ? LEFT_AXIS : a == 18 || a == 22 ? RIGHT_AXIS : 0; q = *e == ',' ? e + 1 : e; }
}
static xinput_pad to_xinput(const android_pad *p, int axes) {
    static const struct { uint8_t key, bit; } map[] = {         /* AKEYCODE_* to XINPUT_GAMEPAD_* */
        { 19, 0 }, { 20, 1 }, { 21, 2 }, { 22, 3 }, { 108, 4 }, { 109, 5 }, { 106, 6 }, { 107, 7 }, { 102, 8 }, { 103, 9 }, { 96, 12 }, { 97, 13 }, { 99, 14 }, { 100, 15 } };
#define KEY(k) (p->buttons[(k) / 32] >> (k) % 32 & 1)
#define AXIS(n) clamp(p->axis[n], -1)                           /* AMOTION_EVENT_AXIS_* */
#define MAX(a, b) ((a) > (b) ? (a) : (b))
    xinput_pad x = { 0 };
    for (int i = 0; i < sizeof map / sizeof *map; i++) x.buttons |= KEY(map[i].key) << map[i].bit;
    x.buttons |= (AXIS(16) < -.5f) << 0 | (AXIS(16) > .5f) << 1 | (AXIS(15) < -.5f) << 2 | (AXIS(15) > .5f) << 3;
    float l = clamp(MAX(p->axis[17], p->axis[23]), 0), r = clamp(MAX(p->axis[18], p->axis[22]), 0);
    x.lt = axes & LEFT_AXIS || l > 0 ? l * 255 : KEY(104) * 255; x.rt = axes & RIGHT_AXIS || r > 0 ? r * 255 : KEY(105) * 255;
    x.lx = AXIS(0) * 32767; x.ly = -AXIS(1) * 32767; x.rx = AXIS(11) * 32767; x.ry = -AXIS(14) * 32767;      /* down is positive on Android */
    return x;
}
static void convert_events(event_buffer *b) {
    if (!b || !b->data || b->size <= 0) return;
    uint8_t *from = b->data, *to = from, *end = from + b->size; int n = 0;
    for (; n < b->count && from + 20 <= end; n++) {
        state_event *e = (void *)from; int size = e->size, step = (size + 3) & ~3;
        if (size < 20 || from + size > end) break;
        if (from + step > end) step = end - from;
        if (e->type == CC('S', 'T', 'A', 'T') && size >= sizeof *e + sizeof(android_pad) && e->format == CC('A', 'G', 'C', ' ')) {
            android_pad p; memcpy(&p, e->state, sizeof p); xinput_pad x = to_xinput(&p, trigger_axes[e->device]);
            if (getenv("PAD_LOG")) fprintf(stderr, "pad %d: buttons %04x triggers %d %d sticks %d %d %d %d\n", e->device, x.buttons, x.lt, x.rt, x.lx, x.ly, x.rx, x.ry);
            memmove(to, e, sizeof *e); e = (void *)to;
            e->format = CC('X', 'I', 'N', 'P'); e->size = sizeof *e + sizeof x; memcpy(e->state, &x, sizeof x); to += e->size;
        } else { if (to != from) memmove(to, from, step); to += step; }
        from += step;
    }
    if (to == from) return;
    if (from < end) { memmove(to, from, end - from); to += end - from; }
    b->size = to - b->data;
}
/* NativeInputSystem.NotifyUpdate(updateType, eventBuffer) */
void orig_f_4b5b670(cpu *restrict c);
volatile int host_seldom; volatile unsigned host_frame;         /* used by cheaper.h */
#include "picture.h"
#include "faster.h"
#include "keep_code.h"
__attribute__((weak)) void companion_tick(void) {}               /* companion_android.c: the second screen */
void f_4b5b670(cpu *restrict c) { int kind = c->r[1]; convert_events((void *)c->r[2]); orig_f_4b5b670(c); if (kind == 1) { host_frame++; keep_code_tick(); faster_tick(); picture_tick(); companion_tick(); } }      /* 1: once per frame */

/* NativeInputSystem.NotifyDeviceDiscovered(deviceId, deviceDescriptor): the string was made for this call, so it is changed in place */
void orig_f_4b5b710(cpu *restrict c);
void f_4b5b710(cpu *restrict c) {
    struct { uint64_t head[2]; int32_t length; uint16_t text[]; } *s = (void *)c->r[2]; char a[4000]; int n = 0;
    if (s) {
        for (; n < s->length && n < sizeof a - 1; n++) a[n] = s->text[n]; a[n] = 0;
        fprintf(stderr, "input device %d: %.600s\n", (int)c->r[1], a);
        static const char x[] = "{\"interface\":\"XInput\",\"type\":\"\",\"product\":\"Controller\",\"capabilities\":\"{\\\"userIndex\\\":0,\\\"type\\\":1,\\\"subType\\\":1,\\\"flags\\\":0}\"}";
        if (strstr(a, "\"AndroidGameController\"")) {
            note_axes(c->r[1], a);
            if (s->length < sizeof x - 1) fprintf(stderr, "note: controller description too short to replace\n");
            else { for (n = 0; x[n]; n++) s->text[n] = x[n]; s->text[n] = 0; s->length = n; }
        }
    }
    orig_f_4b5b710(c);
}

/* AK::SpatialAudio::Init(settings) and AK::SoundEngine::Init(settings, platform settings), in the sound library. The game traces 80 rays for echoes
 * (the library's default is 35), again for every 10 cm walked (default 25) and all in one go: up to 12 ms of the 21 the sound has, so it ran dry
 * while walking. Now the library's defaults, spread over 4 rounds. A round makes 1024 frames instead of 512, so what is done once per round (echoes, events) runs half
 * as often, and 4 of them are ready (85 ms instead of 43). There is room for 2 more, used only after the sound ran dry (sound_android.c).
 * CAIRN_ECHO="<rays> <metres> <spread> <rounds ready> <frames per round> <corners a sound bends round>" tries other values; "80 0.1 1 4 512 4" is the game's own. Weak: absent from builds without sound. */
static struct { int rays; float metres; int spread, rounds, samples, bends; } echo = { 35, 0.25f, 4, 4, 1024, 2 };
static void echo_values(void) { const char *e = getenv("CAIRN_ECHO"); if (e) sscanf(e, "%d %f %d %d %d %d", &echo.rays, &echo.metres, &echo.spread, &echo.rounds, &echo.samples, &echo.bends); }
__attribute__((weak)) void orig_f_7437440(cpu *restrict c);
void f_7437440(cpu *restrict c) {
    struct { uint32_t depth; float metres; uint32_t rays, reflections, diffractions, unused[8], spread; } *s = (void *)c->r[1]; echo_values();
    fprintf(stderr, "sound: echoes: %u rays every %.2f m over %u rounds, now %d, %.2f, %d\n", s->rays, s->metres, s->spread, echo.rays, echo.metres, echo.spread);
    s->rays = echo.rays; s->metres = echo.metres; s->spread = echo.spread; s->diffractions = echo.bends; orig_f_7437440(c);
}
__attribute__((weak)) void orig_f_74be240(cpu *restrict c);
__attribute__((weak)) void sound_share_work(uint8_t *jobs); __attribute__((weak)) void sound_reserve(int rounds, int frames);
void f_74be240(cpu *restrict c) {
    uint8_t *p = (void *)c->r[2]; echo_values();
    int more = sound_reserve && !getenv("CAIRN_ECHO") ? 2 : 0; if (more) sound_reserve(more, echo.samples);
    if (p) { fprintf(stderr, "sound: %u rounds ready, now %d and %d if needed\n", *(uint16_t *)(p + 0x30), echo.rounds, more); *(uint16_t *)(p + 0x30) = echo.rounds + more; }
    if (c->r[1]) { uint32_t *frames = (uint32_t *)(c->r[1] + 0x18); fprintf(stderr, "sound: %u frames a round, now %d\n", *frames, echo.samples); *frames = echo.samples; }
    if (c->r[1] && sound_share_work) sound_share_work((uint8_t *)c->r[1] + 0x38);
    orig_f_74be240(c);
}
