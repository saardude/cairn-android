/* ShaderPropertySheet::FindPropertyIndex, the engine's most used search: where a sheet keeps a value, or -1. It takes 8% of the main thread: the binary
 * search waits for one load after another and ends in a branch that cannot be predicted. Materials of one shader have their values in the same order, so
 * the place found last time for the same name and number of values is nearly always right. It is checked against its two neighbours every time, which
 * makes it the exact answer of the search whatever is in the table; the table may be stale, shared or torn between threads without harm.
 * patch_engine.py puts a jump through ENGINE_SLOT at the start of the engine's own version, which it follows only when we fill the slot in. */
#pragma once
#include <stdint.h>
enum { ENGINE_FIND = 0x6b92fc, ENGINE_FIND_WORD = (int)0xd000a1b0, ENGINE_SLOT = 0x1aefac0, PLACES = 8192 };
static uint16_t find_places[PLACES];
__attribute__((visibility("hidden"))) int find_property(const uint8_t *sheet, int name, int type) {
    const uint64_t *range = (const uint64_t *)(sheet + 0x70) + type; uint64_t from = range[0], count = range[1] - from;
    const int *names = *(const int *const *)(sheet + 0x10) + from;
    if (!count) return -1;
    uint16_t *place = &find_places[((uint32_t)name + (uint32_t)count * 613) % PLACES];
    uint64_t p = __atomic_load_n(place, __ATOMIC_RELAXED);
    if (__builtin_expect(p > count || (p && names[p - 1] >= name) || (p < count && names[p] < name), 0)) {
        uint64_t lo = 0, hi = count; while (lo < hi) { uint64_t m = (lo + hi) / 2; if (names[m] < name) lo = m + 1; else hi = m; }
        p = lo; __atomic_store_n(place, (uint16_t)p, __ATOMIC_RELAXED);
    }
    return p < count && names[p] == name ? (int)(from + p) : -1;
}
