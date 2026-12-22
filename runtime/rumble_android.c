/* Vibration. Two sources: the game's controller code (engine_android.c passes on Unity's rumble command) and the sound library's AkMotion,
 * which looks for an XInput controller. The stronger of the two wins; GameActivity's thread takes the result to the motors.
 * RUMBLE_LOG=1 writes every change to the log. */
#include <jni.h>
#include "shims.h"
static struct { volatile u32 low, high; } from[2];              /* 0..255 */
static volatile u32 changes;
static u32 level(float v) { return v > 0 ? v >= 1 ? 255 : (u32)(v * 255 + .5f) : 0; }     /* also 0 for "not a number" */
void rumble_set(int source, float low, float high) {            /* stays until the next call, as on Windows */
    u32 l = level(low), h = level(high); if (from[source].low == l && from[source].high == h) return;
    from[source].low = l; from[source].high = h; __atomic_fetch_add(&changes, 1, __ATOMIC_SEQ_CST); futex_wake(&changes, 1 << 30);
    if (getenv("RUMBLE_LOG")) fprintf(stderr, "rumble from the %s: low %u, high %u\n", source ? "sound library" : "game", l, h);
}
static int now(void) {
    u32 l = from[0].low > from[1].low ? from[0].low : from[1].low, h = from[0].high > from[1].high ? from[0].high : from[1].high; return l << 8 | h;
}
/* Returns low << 8 | high as soon as it differs from <last>, or after <ms> */
JNIEXPORT jint JNICALL Java_org_cairnport_game_GameActivity_rumble(JNIEnv *env, jclass cls, jint last, jint ms) {
    u32 seen = __atomic_load_n(&changes, __ATOMIC_SEQ_CST); int v = now(); if (v == last) { futex_wait(&changes, seen, ms); v = now(); } return v;
}
W(XInputSetState) { u16 *m = P(1); if (A32(0)) RET(1167); rumble_set(1, m[0] / 65535.f, m[1] / 65535.f); RET(0); }        /* only controller 0 is there */
W(XInputGetCapabilities) {                                      /* XINPUT_CAPABILITIES: a gamepad with every button and both motors */
    u8 *o = P(2); if (A32(0)) RET(1167); memset(o, 0, 20); o[0] = o[1] = 1; *(u16 *)(o + 4) = 0xf3ff; o[6] = o[7] = 255; for (int i = 8; i < 16; i += 2) *(u16 *)(o + i) = 0xffc0; *(u16 *)(o + 16) = *(u16 *)(o + 18) = 0xffff; RET(0);
}
