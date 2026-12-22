/* Calls between Unity's ARM64 engine and translated Windows x64 code. */
#pragma once
#include <stdint.h>
#include "x86rt.h"
typedef struct { const char *name, *sig; } icall_sig;           /* see tools/recomp/icalls.py */
extern const icall_sig icall_sigs[], pinvoke_sigs[]; extern const int icall_nsigs, pinvoke_nsigs;
#define NATIVE_BASE 0x710000000000ull                           /* fake guest addresses of named engine functions */
enum { MAX_NATIVE = 32768 };
uint64_t native_register(const char *name, void *fn);           /* returns the address to give to the guest */
void *native_pointer(uint64_t guest);                           /* and back; 0 if it is not one of those */
void native_call(cpu *c, uint64_t target);                      /* a fake address or a real function pointer */
void native_from_guest_address(void);                           /* asm: the engine jumped to a guest address, which is in x16 */
