#pragma once
#include "x86rt.h"

typedef struct { _Alignas(16) uint8_t b[0x4d0]; } guest_ctx;                /* Windows CONTEXT */
typedef struct { uint32_t code, flags; uint64_t next, address; uint32_t nparams, pad; uint64_t info[15]; } guest_exc;
_Static_assert(sizeof(guest_exc) == 0x98, "EXCEPTION_RECORD");
#define RT_BRIDGE_PC 0x7fffffff0000ull      /* return address of guest calls made by unwind.c */

/* Where a walk continues when it reaches a call that did not come from guest code. next = 0: the guest had called native
 * code with this rsp, which then called back; the registers are those that the callback has to preserve. */
struct rt_bridge { uint64_t rsp; guest_ctx *next; struct rt_bridge *prev; uint64_t caller_rsp; };

extern int rt_eh_log;                                                      /* print what happens to exceptions */
void rt_unwind_add(uint32_t image_rva, uint32_t pdata_rva, uint32_t pdata_size);   /* once per DLL, in the order of their addresses */
uint64_t rt_module_base(uint64_t pc);                           /* of the DLL that contains pc */
const void *rt_lookup(uint64_t pc);
void rt_capture(cpu *c, guest_ctx *x);
uint64_t rt_virtual_unwind(uint32_t want, uint64_t pc, const void *entry, guest_ctx *x, uint64_t *data, uint64_t *frame);
void rt_raise(cpu *c, uint32_t code, uint32_t flags, uint32_t n, const uint64_t *args);
void rt_unwind_ex(cpu *c, uint64_t target_frame, uint64_t target_ip, guest_exc *rec, uint64_t retval);
void rt_unhandled(cpu *c, guest_exc *rec, const char *why);                 /* provided by the host, does not return */
