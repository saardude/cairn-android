/* Which rocks have a real hole. Included by picture.h, after walls.h.
 *
 * ahead_vk.h draws every rock twice, first a little further back. A crack or a hold is thinner than that, but the game also cuts openings: the niche of a bivouac,
 * holes in walls. There the first drawing would show in the hole. What cuts is on layer 20; cracks and holds carry the script WallClipper, everything else there is a
 * hole. Each model that touches one is drawn once, as the game does. A draw is known by its number of corners: a rock that happens to have as many is only slower.
 * holes_tick() looks through the renderers after a part of the world was loaded, a few hundred in each frame, and once more later for what appears afterwards. */
enum { H_CUTS = 20, H_EACH = 300, H_MAX = 512 };
void ahead_without(const uint8_t *counts); enum { AH_COUNTS = 65521 };
static struct { float at[3], half[3]; } h_hole[H_MAX]; static int h_holes, h_at = -1, h_pass, h_n, h_marked; static uint64_t h_list, h_handle, h_type, h_script, h_filter; static uint8_t h_sets[2][AH_COUNTS]; static int h_set; static double h_next;
static uint64_t h_keep(uint64_t type) { if (type) WG(0x6770f0, type, 1); return type; }
static void holes_soon(double now) { h_next = now + 1; }
static void holes_tick(double now) {
    static double began; static int again;
    if (h_at < 0) {
        if (!h_next || now < h_next) return; if (!h_type) h_type = h_keep(w_find_type("UnityEngine", "MeshRenderer")), h_script = h_keep(w_find_type("", "WallClipper")), h_filter = h_keep(w_find_type("UnityEngine", "MeshFilter"));
        h_next = again ? 0 : now + 15; again = !again; if (!h_type || !h_script || !h_filter) return;
        began = now; h_list = WG(0x4aa0c20, h_type, 0); if (!h_list) return; h_handle = WG(0x6770f0, h_list, 1); h_n = *(int *)(h_list + 0x18); h_at = h_pass = h_holes = h_marked = 0; memset(h_sets[!h_set], 0, AH_COUNTS);
        if (getenv("CAIRN_LOG")) fprintf(stderr, "holes: %d renderers found in %.1f ms\n", h_n, (p_clock(CLOCK_MONOTONIC) - now) * 1e3); return;
    }
    for (int end = h_at + H_EACH < h_n ? h_at + H_EACH : h_n; h_at < end; h_at++) {
        uint64_t r = ((uint64_t *)(h_list + 0x20))[h_at]; if (!r || !*(uint64_t *)(r + 0x10)) continue; float b[6];
        if (!h_pass) { uint64_t g = WG(0x4a90e80, r, 0); if ((int)WG(0x4a96760, g, 0) != H_CUTS || WG(0x4a94df0, g, h_script) || h_holes == H_MAX) continue; WG(0x4a22ed0, b, r); memcpy(&h_hole[h_holes++], b, sizeof b); continue; }
        WG(0x4a22ed0, b, r); int hit = 0; for (int i = 0; i < h_holes && !hit; i++) { hit = 1; for (int a = 0; a < 3; a++) if (!(fabsf(b[a] - h_hole[i].at[a]) <= b[a + 3] + h_hole[i].half[a] + .05f)) hit = 0; } if (!hit) continue;
        uint64_t f = WG(0x4a94df0, WG(0x4a90e80, r, 0), h_filter), m = f ? WG(0x4a44ac0, f, 0) : 0; if (!m || !*(uint64_t *)(m + 0x10)) continue;
        for (int k = 0, n = (int)WG(0x4a4d560, m, 0); k < n && k < 16; k++) { uint32_t c = (uint32_t)WG(0x4a49720, m, k); if (c) h_sets[!h_set][c % AH_COUNTS] = 1, h_marked++; }
    }
    if (h_at < h_n) return; if (!h_pass && h_holes) { h_pass = 1; h_at = 0; return; }
    WG(0x6771e0, h_handle, 0); h_list = 0; h_at = -1; h_set = !h_set; ahead_without(h_sets[h_set]); if (getenv("CAIRN_LOG")) fprintf(stderr, "holes: %d, %d models near them, %.0f ms\n", h_holes, h_marked, (p_clock(CLOCK_MONOTONIC) - began) * 1e3);
}
