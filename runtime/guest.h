/* Tables written by tools/recomp/genimage.py */
#pragma once
#include "x86rt.h"
typedef struct { uint32_t rva; void (*fn)(cpu *restrict); } guest_fn;
typedef struct { uint32_t iat; const char *dll, *name; uint32_t ordinal; } guest_import;
typedef struct { const char *name; uint32_t rva; } guest_export;
typedef struct { uint32_t entry, tls_data, tls_size, tls_index, tls_callbacks, pdata, pdata_size; } guest_info;
extern const guest_fn guest_fns[]; extern const uint32_t guest_nfns;
extern const guest_import guest_imports[]; extern const guest_export guest_exports[]; extern const guest_info guest;
/* Another DLL of the game, translated with genimage.py's shift option: it sits `shift` bytes into the guest image. Addresses in these
 * tables include the shift; tables inside the DLL itself (unwind data, exception data) do not. modules.c lists them. */
typedef struct { const char *dll; uint32_t shift, size; const guest_fn *fns; uint32_t nfns; const guest_import *imports; const guest_export *exports; guest_info info; } guest_module;
extern const guest_module *const guest_modules[];
void rt_missing(cpu *c, uint32_t rva);
