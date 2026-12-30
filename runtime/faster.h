/* Loops of the game written anew for this processor. Included by game_patches.c.
 *
 * The game's jobs were made for Unity's Burst compiler, whose code is not translated: what runs here is the plain version meant for the editor.
 * They are called through a pointer, so they can be exchanged while the game runs (host_replace), without a word changed in the converted code.
 *
 * ObiCairnColliderActivatorProcessor.BurstCairnColliderUpdateSquaredDistanceFromNearestPoint: how far every rock of the area is from the rope, in every frame,
 * by asking for x, y and z one after the other with a function call each. 4.4 ms of processor time per frame while climbing, and the main thread waits for it.
 * Here four points of the rope at once; the order of the sums is kept, so every result has the same bits. */
#include <arm_neon.h>
void (*host_replace(uint32_t rva, void (*fn)(cpu *)))(cpu *); void *native_named(const char *name);
enum { NEAREST = 0x1002fd0, NEAREST_START = 0x5f1c400 };        /* the job's loop over a range; the distance it starts with */
static void (*nearest_was)(cpu *); static uint8_t (*job_range)(void *ranges, int job, int *from, int *to);
typedef struct { const uint8_t *in_use; uint64_t n0; const float *centre; uint64_t n1; const float *half; uint64_t n2; const struct { const float *at; int n; } *rope; float *out; } nearest_job;      /* arrays of three floats */
static float nearest_one(const nearest_job *j, int i) {
    const float *c = j->centre + i * 3, *h = j->half + i * 3, *p = j->rope->at, start = *(const float *)(IMG + NEAREST_START); int n = j->rope->n, k = 0; float best = start; float32x4_t zero = vdupq_n_f32(0), low = vdupq_n_f32(start);
    for (; k + 4 <= n; k += 4) {
        float32x4x3_t q = vld3q_f32(p + k * 3); float32x4_t d[3]; for (int a = 0; a < 3; a++) d[a] = vmaxnmq_f32(vsubq_f32(vabsq_f32(vsubq_f32(vdupq_n_f32(c[a]), q.val[a])), vdupq_n_f32(h[a])), zero);
        low = vminq_f32(low, vaddq_f32(vaddq_f32(vmulq_f32(d[1], d[1]), vmulq_f32(d[0], d[0])), vmulq_f32(d[2], d[2])));
    }
    best = vminvq_f32(low); for (; k < n; k++) { float s[3]; for (int a = 0; a < 3; a++) { float v = __builtin_fabsf(c[a] - p[k * 3 + a]) - h[a]; v = v > 0 ? v : 0; s[a] = v * v; } float v = s[1] + s[0] + s[2]; if (!(v > best)) best = v; }
    return best;
}
static void nearest(cpu *c) {
    const nearest_job *j = (void *)c->r[1]; void *ranges = (void *)c->r[9]; int job = *(int *)(c->r[4] + 0x28), from = 0, to = 0;
    if (!p_faster) { nearest_was(c); return; }
    while (job_range(ranges, job, &from, &to) & 1) for (int i = from; i < to; i++) if (j->in_use[i]) j->out[i] = nearest_one(j, i);
}
/* Billboard: 200 pictures that turn towards the camera, each of them for every camera of every frame, seen or not: 5.6 % of the main thread. One that no camera saw
 * in the last frame is now turned in every fourth frame only. Those that keep a place on the screen, or switch themselves off after a while, stay as they are. */
enum { TURN = 0x3387e00, TURN_BACK = 0x3387ec0, TINT = 0x3387cd0 };
static void (*turn_was)(cpu *), (*turn_back_was)(cpu *), (*tint_was)(cpu *); static uint8_t (*seen_native)(uint64_t); static int (*frame_native)(void);
static int board_idle(uint64_t b) {
    if (!p_faster || !b || *(uint8_t *)(b + 0x54)) return 0;
    uint64_t r = *(uint64_t *)(b + 0xc0), n = r ? *(uint64_t *)(r + 0x10) : 0; if (!n) return 0;
    return ((unsigned)frame_native() + (unsigned)(b >> 5)) % 4 && !seen_native(n);
}
static void turn(cpu *c) { if (board_idle(c->r[1])) { c->r[4] += 8; return; } turn_was(c); }
static void turn_back(cpu *c) { uint64_t b = c->r[1]; if (p_faster && b && !*(uint8_t *)(b + 0x54)) { c->r[4] += 8; return; } turn_back_was(c); }
static void tint(cpu *c) { uint64_t b = c->r[1]; if (b && !(*(float *)(b + 0x8c) > 0) && board_idle(b)) { c->r[4] += 8; return; } tint_was(c); }
static void boards_start(void) {
    if (getenv("CAIRN_FASTER") && !atoi(getenv("CAIRN_FASTER"))) return;
    seen_native = native_named("UnityEngine.Renderer::get_isVisible_Injected"); frame_native = native_named("UnityEngine.Time::get_frameCount"); if (!seen_native || !frame_native) { fprintf(stderr, "billboards: off\n"); return; }
    turn_was = host_replace(TURN, turn); turn_back_was = host_replace(TURN_BACK, turn_back); tint_was = host_replace(TINT, tint); fprintf(stderr, "billboards: %s\n", turn_was && turn_back_was && tint_was ? "on" : "no such function");
}
static void faster_start(void) {
    job_range = native_named("Unity.Jobs.LowLevel.Unsafe.JobsUtility::GetWorkStealingRange"); if (!job_range || getenv("CAIRN_FASTER") && !atoi(getenv("CAIRN_FASTER"))) { fprintf(stderr, "faster: off\n"); return; }
    nearest_was = host_replace(NEAREST, nearest); fprintf(stderr, "faster: %s\n", nearest_was ? "on" : "no such function");
}
static void faster_tick(void) {
    static int first; if (!first) first = 1, faster_start(), boards_start();
}
