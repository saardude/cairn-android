/* RT_TSO=2 uses ARM's load-acquire/store-release instructions, which trap (SIGBUS) when an access crosses a
 * 16-byte boundary. x86 allows such accesses, so do them by hand: plain bytes plus a barrier, then carry on. */
#pragma once
#include <signal.h>
#include <string.h>
#include <ucontext.h>
static volatile unsigned long tso_fixups;
static int tso_fixup(ucontext_t *u) {
    uint32_t i = *(uint32_t *)u->uc_mcontext.pc; unsigned size = i >> 30, rt = i & 31, rn = i >> 5 & 31; int load, off = 0, sign = 0;
    if ((i & 0x3ffffc00) == 0x38bfc000) load = 1;                       /* ldapr */
    else if ((i & 0x3ffffc00) == 0x08dffc00) load = 1;                  /* ldar */
    else if ((i & 0x3ffffc00) == 0x089ffc00) load = 0;                  /* stlr */
    else if ((i & 0x3f200c00) == 0x19000000) {                          /* stlur, ldapur, ldapurs* */
        unsigned op = i >> 22 & 3; load = op != 0; sign = op == 2 ? 64 : op == 3 ? 32 : 0; off = (int)(i << 11) >> 23;
    } else return 0;
    uint8_t *a = (uint8_t *)((rn == 31 ? u->uc_mcontext.sp : u->uc_mcontext.regs[rn]) + off); uint64_t v = 0; unsigned n = 1u << size;
    if (load) {
        memcpy(&v, a, n); __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (sign) { v = (uint64_t)((int64_t)(v << (64 - 8 * n)) >> (64 - 8 * n)); if (sign == 32) v = (uint32_t)v; }
        if (rt != 31) u->uc_mcontext.regs[rt] = v;
    } else { if (rt != 31) v = u->uc_mcontext.regs[rt]; __atomic_thread_fence(__ATOMIC_RELEASE); memcpy(a, &v, n); }
    u->uc_mcontext.pc += 4; __atomic_fetch_add(&tso_fixups, 1, __ATOMIC_RELAXED);
    return 1;
}
