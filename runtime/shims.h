/* How a Windows function is written: W(Name) { ... } with A(n) its n-th argument and RET(value). Used by win32_android.c, sync_android.c
 * and sound_android.c; the linker collects all of them in one table. */
#pragma once
#include "host_android.h"
typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef uint8_t u8;
typedef struct { const char *name; void (*fn)(cpu *c); } shim;
#define A(n) ((n) == 0 ? c->r[1] : (n) == 1 ? c->r[2] : (n) == 2 ? c->r[8] : (n) == 3 ? c->r[9] : *(u64 *)(c->r[4] + 0x28 + 8 * ((n) - 4)))
#define A32(n) ((u32)A(n))
#define P(n) ((void *)A(n))
#define RET(v) do { c->r[0] = (u64)(v); return; } while (0)
#define FAIL(e, v) do { set_error(e); RET(v); } while (0)
#define WX(id, str) static void w_##id(cpu *c); static const shim s_##id __attribute__((section("shims"), used, aligned(8))) = { str, w_##id }; static void w_##id(cpu *c)
#define W(id) WX(id, #id)
#define ALWAYS(id, v) W(id) { RET(v); }
static inline void set_error(u32 e) { if (me) me->last_error = e; }
void *heap_new(u64 n, int zero);                                /* freed by the guest: CoTaskMemFree, LocalFree, ... */
int host_path(const u16 *w, char *o);                           /* o: 1024 bytes */
void apc_queue(u64 routine, u64 a, u64 b, u64 d);               /* routine(a, b, d) on this thread at its next alertable wait */
void event_set(void *handle);                                   /* SetEvent for code outside the guest */
