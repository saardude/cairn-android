/* Less work on the main thread. Included by engine_android.c.
 *
 * 1. Small questions the engine asks the game code hundreds of times a frame are answered here, without setting up a call into the translated code:
 *    storing a pointer into an object (with the collector's mark, as f_677180 does it) and a method's number of parameters.
 * 2. A few scripts only show or place something and use neither the time that passed nor a button: the button prompts, the places of sounds, which things can
 *    be used here, and the light of the day. With <host_seldom> set (Smooth+) each of them runs in every second frame, half of them in one and half in the other,
 *    and the light of the day, which also draws the sky's mirror image anew each time (1.2 ms of the graphics chip), in every fourth.
 *    They read neither the time nor input; scripts that count time must run in every frame. */
enum { GC_MARKS_ON = 0x687b480, GC_MARKS = 0x68e90c0, WBARRIER = 0x677180 };
static inline __attribute__((always_inline)) int quick(uint32_t rva, uint64_t a, uint64_t field, uint64_t value, uint64_t *r) {
    if (rva == WBARRIER) {
        __atomic_store_n((uint64_t *)field, value, __ATOMIC_RELEASE);
        if (*(volatile uint32_t *)(IMG + GC_MARKS_ON)) { uint32_t k = field >> 12 & 0x1fffff; uint64_t *w = (uint64_t *)(IMG + GC_MARKS) + (k >> 6), bit = 1ull << (k & 63);
            if (!(__atomic_load_n(w, __ATOMIC_RELAXED) & bit)) __atomic_fetch_or(w, bit, __ATOMIC_SEQ_CST); }      /* mostly set already; the collector clears marks only with all threads stopped */
        *r = 0; return 1;
    }
    return 0;
}
static const uint32_t seldom[] = { 0x3780170 /* GameplayPromptHud.Update */, 0x3783f80 /* GameplayPromptUI.LateUpdate */, 0x3ac4580 /* InteractionProvidersManager.Update */,
                                   0x07a1b40 /* AkGameObj.Update */, 0x3427e60 /* NightDayCycle.Update */ };
static inline int skip_now(uint64_t m, uint64_t self) {         /* m: MethodInfo, whose first member is the method's address */
    extern volatile int host_seldom; extern volatile unsigned host_frame; if (!host_seldom) return 0;
    uint64_t rva = *(uint64_t *)m - (uint64_t)IMG;
    for (unsigned i = 0; i < sizeof seldom / sizeof *seldom; i++) if (seldom[i] == rva) return (host_frame + i + (unsigned)(self >> 5)) & (i == 4 ? 3 : 1);
    return 0;
}
