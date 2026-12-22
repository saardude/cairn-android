/* Shared by host_android.c (running translated code) and win32_android.c (the Windows functions it calls). */
#pragma once
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "guest.h"
#include "unwind.h"

typedef struct obj { int type, refs; } obj;                     /* what a guest HANDLE points to */
enum { H_FILE = 0x46494c45, H_THREAD = 0x54485244, H_MAP = 0x4d415050, H_FIND = 0x46494e44, H_EVENT = 0x45564e54, H_SEM = 0x53454d41 };
typedef struct thr {
    obj h; int tid, suspend, stopped, started, done; uint32_t exit_code, last_error;
    uint64_t sp, lo, hi;                                        /* sp: valid while stopped; [lo, hi): what the collector may scan */
    uint64_t glo;                                               /* the guest stack is [glo, hi) */
    uint64_t host_sp, host_hi;                                  /* translated C code keeps guest values on the host stack too: [host_sp, host_hi) */
    uint64_t native_rsp;                                        /* guest rsp of the innermost call from guest to native code, or 0 */
    uint64_t fn, arg; int hold, foreign; cpu *c;
    struct apc *apcs;                                           /* sync_android.c: routines waiting for an alertable wait */
    uint64_t slots[1088];                                       /* Tls and Fls values */
} thr;
extern _Thread_local thr *me;
#define PLUGIN_BASE 0x708000000000ull                           /* plugins_android.c: stand-ins for the game's Windows plugins */
uint64_t module_open(const char *dll), module_find(uint64_t handle, const char *name);     /* DLLs of the game that were translated as well */
uint64_t plugin_open(const char *file), plugin_find(uint64_t handle, const char *name); void plugin_call(cpu *c, uint64_t target);
extern uint64_t engine_base, engine_lo, engine_hi;                  /* where Unity's code is, for crash reports */
extern uint32_t img_size; extern char game_dir[512]; extern int verbose;
extern thr *volatile threads[512];

_Noreturn void die(cpu *c, const char *what, uint64_t a);
cpu *rt_current(void);
uint64_t call_guest(uint64_t target, uint64_t a, uint64_t b, uint64_t d, uint64_t e);
uint64_t call_guest8(uint64_t target, const uint64_t *a);       /* eight integer arguments */
void push_host_stacks(void);                                    /* for the collector, while other threads are stopped */
extern uint32_t gc_push_stack_rva, gc_push_all_return_rva;
double call_dd(uint32_t rva, double a, double b, int single);
thr *start_thread(uint64_t (*host)(void *), void *hostarg, uint64_t guest_fn, uint64_t guest_arg, int hold);
void futex_wait(volatile void *p, uint32_t v, int64_t ms);      /* ms < 0: forever. Returns also for no reason */
int futex_wait_r(volatile void *p, uint32_t v, int64_t ms);     /* 0 = timed out */
void futex_wake(volatile void *p, int n);
uint64_t shim_address(const char *dll, const char *name, uint32_t ordinal);  /* a guest function pointer to a Windows function */
uint64_t shim_find(const char *name);                           /* 0 when there is none */
void shim_call(cpu *c, uint64_t target);
void rumble_set(int source, float low, float high);              /* rumble_android.c: 0 the game, 1 the sound library; 0..1 */
void fls_thread_exit(thr *t);
#define SHIM_BASE 0x700000000000ull                             /* above Android's 39-bit user space */
