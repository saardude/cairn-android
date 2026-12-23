/* The walls' own detail distance. Included by picture.h.
 *
 * Every climbable rock is a group of three to five models, and the engine shows a simpler one the smaller the rock is on the screen. How soon is one number for
 * the whole scene, the detail distance: 1.5 in Original. Lowering it is a good saving on trees and props, but a player reads the wall from the ground to plan a
 * way up, and a simpler model has other edges and cracks than the rock the hands will find. So rocks (everything on layer 6, about 3300 of 4270 groups around the
 * first bivouac, no trees) get their own: a group's size is multiplied by <walls wanted> / <detail distance of the scene>, which moves only that group's changes.
 * walls_want() sets it, walls_loaded() says that a part of the world was loaded, walls_tick() does a few hundred groups in each frame. */
enum { W_ROCK = 6, W_TABLE = 32768, W_EACH = 400 };
typedef struct { int id; float size; } w_entry;                 /* the size the game gave it */
static w_entry w_tables[2][W_TABLE]; static int w_now, w_count, w_at = -1, w_n, w_type_tried; static uint64_t w_list, w_handle, w_type; static float w_want, w_small, w_factor = 1, w_factor_small = 1; static volatile int w_again;
#define WG(rva, a, b) call_guest((uint64_t)IMG + (rva), (uint64_t)(a), (uint64_t)(b), 0, 0)
static uint64_t w_call(const char *n, uint64_t a, uint64_t b, uint64_t c) { for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, n)) return call_guest((uint64_t)IMG + e->rva, a, b, c, 0); return 0; }
static uint64_t w_find_class(const char *space, const char *name) {
    uint64_t n = 0, *as = (uint64_t *)w_call("il2cpp_domain_get_assemblies", w_call("il2cpp_domain_get", 0, 0, 0), (uint64_t)&n, 0);
    for (uint64_t i = 0; i < n; i++) { uint64_t k = w_call("il2cpp_class_from_name", w_call("il2cpp_assembly_get_image", as[i], 0, 0), (uint64_t)space, (uint64_t)name); if (k) return k; } return 0;
}
static uint64_t w_find_type(const char *space, const char *name) { uint64_t k = w_find_class(space, name); return k ? w_call("il2cpp_type_get_object", w_call("il2cpp_class_get_type", k, 0, 0), 0, 0) : 0; }
static w_entry *w_slot(w_entry *t, int id) { uint32_t k = (uint32_t)id * 2654435761u >> 17; while (t[k].id && t[k].id != id) k = (k + 1) & (W_TABLE - 1); return &t[k]; }
static volatile int h_loaded; void walls_loaded(void) { w_again = 1; h_loaded = 1; }
static void walls_want(float w, float small) { if (w != w_want || small != w_small) { w_want = w; w_small = small; w_again = 1; } else if (w) w_again = 1; }    /* the scene's own distance may have changed */
static void walls_tick(void) {
    static double from; static int set;
    if (w_at < 0) {
        if (!w_again || (!w_want && !w_count)) return; w_again = 0;
        if (!w_type && !(w_type = w_find_type("UnityEngine", "LODGroup"))) return; if (!w_type_tried) w_type_tried = 1, WG(0x6770f0, w_type, 1);
        WG(0x4a19530, 0, 0); float scene = rt_current()->v[0].f[0]; w_factor = w_want && scene > 0 ? w_want / scene : 1; w_factor_small = w_small && scene > 0 ? w_small / scene : w_factor;
        from = p_clock(CLOCK_MONOTONIC); w_list = WG(0x4aa0c20, w_type, 0); if (!w_list) return; w_handle = WG(0x6770f0, w_list, 1); w_n = *(int *)(w_list + 0x18); w_at = set = 0; w_count = 0; memset(w_tables[!w_now], 0, sizeof w_tables[0]);
        if (getenv("CAIRN_LOG")) fprintf(stderr, "walls: %d groups found in %.1f ms, detail %g x %g\n", w_n, (p_clock(CLOCK_MONOTONIC) - from) * 1e3, scene, w_factor);
        return;
    }
    w_entry *was = w_tables[w_now], *is = w_tables[!w_now]; int end = w_at + W_EACH < w_n ? w_at + W_EACH : w_n;
    for (; w_at < end; w_at++) {
        uint64_t g = ((uint64_t *)(w_list + 0x20))[w_at]; if (!g || !*(uint64_t *)(g + 0x10)) continue;                       /* unloaded in the meantime */
        if ((int)WG(0x4a96760, WG(0x4a90e80, g, 0), 0) != W_ROCK) continue; int id = (int)WG(0x4a9f4d0, g, 0); if (!id || w_count > W_TABLE * 3 / 4) continue;
        WG(0x4a47500, g, 0); float size = rt_current()->v[0].f[0], own = size; w_entry *e = w_slot(was, id); if (e->id) own = e->size; float by = own < 1 ? w_factor_small : w_factor;
        if (own * by != size) { rt_current()->v[1].f[0] = own * by; WG(0x4a475a0, g, 0); set++; }
        if (w_factor != 1 || w_factor_small != 1) { e = w_slot(is, id); e->id = id; e->size = own; w_count++; }
    }
    if (w_at < w_n) return;
    WG(0x6771e0, w_handle, 0); w_list = 0; w_at = -1; w_now = !w_now; if (getenv("CAIRN_LOG")) fprintf(stderr, "walls: %d rocks, %d changed, %.0f ms\n", w_count, set, (p_clock(CLOCK_MONOTONIC) - from) * 1e3);
}
