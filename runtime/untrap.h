/* Unaligned memory accesses that trap, mended while the game runs. The translated code reads and writes with ldapr/stlr, which keep x86's order between threads
 * but trap when an access crosses 16 bytes; tso_fixup() then does it by hand, at a microsecond or two a time. unaligned.txt has the functions found beforehand, and
 * every new place in the game brings others: 80,000 to 290,000 traps a second were seen, a tenth of the main thread and a quarter of the sound threads.
 * Here an instruction that trapped often is replaced by a jump to  ldur; dmb ishld; b back  or  dmb ish; stur; b back.  Those allow any address and order at least
 * as much. The signal handler only counts; host_untrap(), called now and then from an ordinary thread, does the work. Android allows no writing to a library's code,
 * so a page is copied, changed and moved over the old one in one step: a thread running there sees the old or the new page, and both do the same. The jumps' targets
 * live in the unused pages the linker leaves on both sides of the code (a jump reaches 128 MB, the code is 200 MB). Without such pages all stays as it was. */
#include <sys/mman.h>
#include <sys/syscall.h>
enum { UT_PAGE = 4096, UT_OFTEN = 400, UT_SPOTS = 4096, UT_TODO = 512 };
static struct { volatile uint64_t pc; volatile uint32_t n; } ut_spot[UT_SPOTS];
static volatile uint64_t ut_todo[UT_TODO]; static volatile uint32_t ut_put; static int ut_on = 1;
static struct { uint64_t at; uint32_t size, used; uint8_t *copy; } ut_cave[2]; static uint64_t ut_lo, ut_hi; static unsigned ut_done, ut_failed;

static void untrap_count(uint64_t pc) {                         /* in the signal handler */
    if (!ut_on) return;
    for (uint32_t k = 0, h = (uint32_t)(pc >> 2) * 2654435761u >> 20; k < 8; k++, h = (h + 1) % UT_SPOTS) {
        uint64_t was = ut_spot[h].pc; if (!was && __atomic_compare_exchange_n(&ut_spot[h].pc, &was, pc, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) was = pc;
        if (was != pc) continue;
        if (__atomic_add_fetch(&ut_spot[h].n, 1, __ATOMIC_RELAXED) == UT_OFTEN) { uint32_t i = __atomic_fetch_add(&ut_put, 1, __ATOMIC_RELAXED); if (i < UT_TODO) __atomic_store_n(&ut_todo[i], pc, __ATOMIC_RELEASE); }
        return;
    }
}
static int untrap_done(uint64_t pc) {                           /* it trapped, and was mended before the signal handler could look at it: run it again */
    uint32_t i = *(volatile uint32_t *)pc; if (i >> 26 != 5) return 0; uint64_t to = pc + ((int64_t)((uint64_t)i << 38) >> 36);
    for (int k = 0; k < 2; k++) if (to - ut_cave[k].at < ut_cave[k].size) return 1; return 0;
}
static int ut_swap(uint64_t at, const uint8_t *with) {          /* puts a new page of code at <at> */
    uint8_t *p = mmap(0, UT_PAGE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (p == MAP_FAILED) return 0;
    memcpy(p, with, UT_PAGE); __builtin___clear_cache((char *)p, (char *)p + UT_PAGE);
    if (mprotect(p, UT_PAGE, PROT_READ | PROT_EXEC) || mremap(p, UT_PAGE, UT_PAGE, MREMAP_MAYMOVE | MREMAP_FIXED, (void *)at) != (void *)at) { munmap(p, UT_PAGE); return 0; }
    __builtin___clear_cache((char *)at, (char *)at + UT_PAGE); return 1;
}
static int ut_find(void) {                                      /* our code, and the empty pages around it */
    FILE *f = fopen("/proc/self/maps", "r"); if (!f || sysconf(_SC_PAGESIZE) != UT_PAGE) { if (f) fclose(f); return 0; }
    char l[600]; uint64_t a, b, me = (uint64_t)&ut_find, gap = 0, gap_end = 0; char r[5];
    while (fgets(l, sizeof l, f)) {
        if (sscanf(l, "%lx-%lx %4s", &a, &b, r) != 3) continue; int none = !strncmp(r, "---", 3);
        if (ut_hi) { if (none && a == ut_hi) ut_cave[1].at = a, ut_cave[1].size = b - a > 65536 ? 65536 : b - a; break; }
        if (a <= me && me < b) { ut_lo = a; ut_hi = b; if (gap_end == a) ut_cave[0].at = gap, ut_cave[0].size = b - a && gap_end - gap > 65536 ? 65536 : gap_end - gap; }
        else if (none) gap = a, gap_end = b;
    }
    fclose(f); for (int k = 0; k < 2; k++) if (ut_cave[k].size) ut_cave[k].copy = calloc(1, ut_cave[k].size);
    return ut_cave[0].size || ut_cave[1].size;
}
static int ut_jump(uint64_t from, uint64_t to, uint32_t *i) { int64_t d = (int64_t)(to - from); *i = 0x14000000 | (d >> 2 & 0x3ffffff); return d >= -(128ll << 20) && d < 128ll << 20; }
static int ut_mend(uint64_t pc, uint32_t *place) {              /* writes the new pieces; <place>: the instruction's copy */
    uint32_t i = *place, plain, s[3]; int load;
    if ((i & 0x3ffffc00) == 0x38bfc000 || (i & 0x3ffffc00) == 0x08dffc00) load = 1, plain = (i & 0xc00003ff) | 0x38400000;     /* ldapr, ldar */
    else if ((i & 0x3ffffc00) == 0x089ffc00) load = 0, plain = (i & 0xc00003ff) | 0x38000000;                                    /* stlr */
    else if ((i & 0x3f200c00) == 0x19000000) load = (i >> 22 & 3) != 0, plain = i ^ 0x21000000;                                  /* stlur, ldapur, ldapurs* */
    else return 0;
    for (int k = 0; k < 2; k++) {
        if (ut_cave[k].used + 12 > ut_cave[k].size) continue; uint64_t at = ut_cave[k].at + ut_cave[k].used; uint32_t go;
        if (!ut_jump(pc, at, &go) || !ut_jump(at + 8, pc + 4, &s[2])) continue;
        s[0] = load ? plain : 0xd5033bbf; s[1] = load ? 0xd50339bf : plain; memcpy(ut_cave[k].copy + ut_cave[k].used, s, 12);
        uint64_t first = ut_cave[k].used / UT_PAGE, last = (ut_cave[k].used + 11) / UT_PAGE; for (uint64_t p = first; p <= last; p++) if (!ut_swap(ut_cave[k].at + p * UT_PAGE, ut_cave[k].copy + p * UT_PAGE)) return 0;
        ut_cave[k].used += 12; *place = go; return 1;
    }
    return 0;
}
void host_untrap(void) {                                        /* one thread only */
    static uint32_t next; static int ready; uint32_t end = ut_put < UT_TODO ? ut_put : UT_TODO; if (next == end || !ut_on) return;
    if (!ready) { const char *e = getenv("CAIRN_UNTRAP"); if ((e && !atoi(e)) || !ut_find()) { ut_on = 0; fprintf(stderr, "untrap: off\n"); return; } ready = 1; }
    static uint32_t page[UT_PAGE / 4]; unsigned before = ut_done;
    for (; next < end; next++) {
        uint64_t pc = __atomic_load_n(&ut_todo[next], __ATOMIC_ACQUIRE); if (!pc) break;
        if (pc < ut_lo || pc >= ut_hi) { ut_failed++; continue; }
        uint64_t at = pc & ~(uint64_t)(UT_PAGE - 1); memcpy(page, (void *)at, UT_PAGE);
        if (ut_mend(pc, &page[(pc - at) / 4]) && ut_swap(at, (uint8_t *)page)) ut_done++; else ut_failed++;
    }
    if (ut_done != before) fprintf(stderr, "untrap: %u places mended, %u not\n", ut_done, ut_failed);
}
