/* Windows x64 structured exception handling for translated code.
 *
 * Walks the guest stack with the guest image's own unwind tables and calls the guest's own (translated)
 * language handlers, such as __CxxFrameHandler4. Resuming in the middle of a translated function uses the
 * rt_frame that every function with a catch block registers on entry (see RT_EH_ENTER in x86rt.h).
 * No Windows headers: this file is shared with the Android host.
 */
#include <stdio.h>
#include <stdlib.h>
#include "unwind.h"

/* CONTEXT field offsets; the guest's C runtime reads these structures itself */
enum { CTX_FLAGS = 0x30, CTX_MXCSR = 0x34, CTX_RIP = 0xf8, CTX_XMM = 0x1a0 };
#define CTX_R(x, n) (*(uint64_t *)((x)->b + 0x78 + 8 * (n)))
#define CTX_PC(x) (*(uint64_t *)((x)->b + CTX_RIP))
#define CTX_V(x, n) (*(xmm *)((x)->b + CTX_XMM + 16 * (n)))

typedef struct { uint32_t begin, end, info; } rtfn;
typedef struct {
    uint64_t pc, base, fn, frame, target_ip, ctx, handler, data, history; uint32_t scope, fill;
} dispatcher;
typedef struct { uint64_t handler, data, frame; const rtfn *fn; } frame_info;

int rt_eh_log;
static struct { uint64_t base; const rtfn *table; uint32_t count; } mods[8]; static int nmods;
static uint64_t base(void) { return (uint64_t)IMG; }

void rt_unwind_add(uint32_t image_rva, uint32_t pdata_rva, uint32_t pdata_size) {
    const rtfn *table = (const rtfn *)(IMG + pdata_rva); uint32_t count = pdata_size / 12;
    while (count && !table[count - 1].begin) count--;
    if (nmods == 8) abort();
    mods[nmods].table = table; mods[nmods].count = count; mods[nmods++].base = base() + image_rva;
}
static int module_of(uint64_t pc) { int m = nmods - 1; while (m > 0 && pc < mods[m].base) m--; return m; }
uint64_t rt_module_base(uint64_t pc) { return mods[module_of(pc)].base; }
const void *rt_lookup(uint64_t pc) {
    int k = module_of(pc); const rtfn *table = mods[k].table; uint64_t mb = mods[k].base;
    uint32_t a = (uint32_t)(pc - mb), lo = 0, hi = mods[k].count;
    if (pc - mb >= 0xffffffffu) return 0;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (table[m].begin <= a) lo = m + 1; else hi = m; }
    if (!lo || a >= table[lo - 1].end) return 0;
    const rtfn *f = &table[lo - 1];
    while (f->info & 1) f = (const rtfn *)(mb + (f->info & ~1u));
    return f;
}
void rt_capture(cpu *c, guest_ctx *x) {         /* state as it will be once the current import has returned */
    memset(x, 0, sizeof *x);
    *(uint32_t *)(x->b + CTX_FLAGS) = 0x10000b; *(uint32_t *)(x->b + CTX_MXCSR) = 0x1f80;
    for (int i = 0; i < 16; i++) { CTX_R(x, i) = c->r[i]; CTX_V(x, i) = c->v[i]; }
    CTX_PC(x) = *(uint64_t *)c->r[4]; CTX_R(x, 4) = c->r[4] + 8;
}

/* Undo one frame. The pc is always a return address, so the prologue has completed. */
uint64_t rt_virtual_unwind(uint32_t want, uint64_t pc, const void *entry, guest_ctx *x, uint64_t *data, uint64_t *frame) {
    const rtfn *f = entry; uint64_t mb = rt_module_base(pc), handler = 0; int first = 1, machine = 0;
    for (;; first = 0) {
        const uint8_t *u = (const uint8_t *)(mb + f->info); unsigned n = u[2], reg = u[3] & 15, off = (u[3] >> 4) * 16;
        const uint16_t *k = (const uint16_t *)(u + 4);
        uint32_t at = (uint32_t)(pc - mb) - f->begin;
        if (first) {
            *frame = CTX_R(x, 4);
            if (reg) {                          /* the frame register counts once the prologue has set it */
                int set = at >= u[1];
                for (unsigned i = 0; i < n && !set; i++) if ((k[i] >> 8 & 15) == 3 && (k[i] & 0xff) <= at) set = 1;
                if (set) *frame = CTX_R(x, reg) - off;
            }
        }
        for (unsigned i = 0; i < n; i++) {
            unsigned op = k[i] >> 8 & 15, info = k[i] >> 12, done = !first || (k[i] & 0xff) <= at;
            unsigned extra = op == 1 ? (info ? 2 : 1) : op == 4 || op == 8 ? 1 : op == 5 || op == 9 ? 2 : 0;
            uint64_t v = extra == 1 ? k[i + 1] : extra == 2 ? k[i + 1] | (uint32_t)k[i + 2] << 16 : 0;
            i += extra;
            if (!done) continue;
            switch (op) {
            case 0: CTX_R(x, info) = *(uint64_t *)CTX_R(x, 4); CTX_R(x, 4) += 8; break;
            case 1: CTX_R(x, 4) += info ? v : v * 8; break;
            case 2: CTX_R(x, 4) += info * 8 + 8; break;
            case 3: CTX_R(x, 4) = CTX_R(x, reg) - off; break;
            case 4: CTX_R(x, info) = *(uint64_t *)(*frame + v * 8); break;
            case 5: CTX_R(x, info) = *(uint64_t *)(*frame + v); break;
            case 8: memcpy(&CTX_V(x, info), (void *)(*frame + v * 16), 16); break;
            case 9: memcpy(&CTX_V(x, info), (void *)(*frame + v), 16); break;
            case 10: { uint64_t s = CTX_R(x, 4) + (info ? 8 : 0); CTX_PC(x) = *(uint64_t *)s; CTX_R(x, 4) = *(uint64_t *)(s + 24); machine = 1; break; }
            default: break;                     /* 6: epilogue descriptions of version 2 */
            }
        }
        const uint8_t *tail = u + 4 + 2 * ((n + 1) & ~1u);
        if (u[0] >> 3 & 4) { f = (const rtfn *)tail; continue; }
        if (first || !handler) if (u[0] >> 3 & want) { handler = mb + *(uint32_t *)tail; *data = (uint64_t)tail + 4; }
        break;
    }
    if (!machine) { CTX_PC(x) = *(uint64_t *)CTX_R(x, 4); CTX_R(x, 4) += 8; }
    return handler;
}

/* Move to the next frame that has unwind data. 0 = end of the guest stack. */
static int next_frame(cpu *c, guest_ctx *x, const rtfn **fn) {
    for (int i = 0; i < 100000; i++) {
        if (CTX_PC(x) == RT_BRIDGE_PC) {
            struct rt_bridge *b = c->bridges;
            while (b && b->rsp != CTX_R(x, 4)) b = b->prev;
            if (!b) return 0;
            if (b->next) *x = *b->next; else { CTX_PC(x) = *(uint64_t *)b->caller_rsp; CTX_R(x, 4) = b->caller_rsp + 8; }
            continue;
        }
        if (CTX_PC(x) - base() >= 0xffffffffu) return 0;
        if ((*fn = rt_lookup(CTX_PC(x)))) return 1;
        CTX_PC(x) = *(uint64_t *)CTX_R(x, 4); CTX_R(x, 4) += 8;     /* leaf */
    }
    return 0;
}

/* Call guest code from here; `next` is where a stack walk that passes this call continues. */
static uint64_t bridged(cpu *c, guest_ctx *next, uint64_t target, uint64_t a, uint64_t b, uint64_t d, uint64_t e) {
    uint64_t rsp = c->r[4]; struct rt_bridge br;
    c->r[4] = ((rsp - 256) & ~15ull) - 32;
    c->r[1] = a; c->r[2] = b; c->r[8] = d; c->r[9] = e;
    br.rsp = c->r[4]; br.next = next; br.prev = c->bridges; c->bridges = &br;
    push64(c, RT_BRIDGE_PC);
    rt_dispatch(c, target);
    c->bridges = br.prev; c->r[4] = rsp;
    return c->r[0];
}

void rt_raise(cpu *c, uint32_t code, uint32_t flags, uint32_t n, const uint64_t *args) {
    guest_ctx at, x, after; guest_exc rec; const rtfn *fn;
    rt_capture(c, &at); x = at;
    memset(&rec, 0, sizeof rec);
    rec.code = code; rec.flags = flags & 1; rec.address = CTX_PC(&at); rec.nparams = n > 15 ? 15 : n;
    if (args) memcpy(rec.info, args, rec.nparams * 8);
    if (rt_eh_log) fprintf(stderr, "eh: raise %x from %llx rsp %llx\n", code, (unsigned long long)(CTX_PC(&at) - base()), (unsigned long long)CTX_R(&at, 4));
    while (next_frame(c, &x, &fn)) {
        dispatcher d = { .pc = CTX_PC(&x), .base = rt_module_base(CTX_PC(&x)), .fn = (uint64_t)fn };
        after = x;
        uint64_t data = 0, frame, h = rt_virtual_unwind(1, d.pc, fn, &after, &data, &frame);
        if (h) {
            d.frame = frame; d.ctx = (uint64_t)&after; d.handler = h; d.data = data;
            if (rt_eh_log) fprintf(stderr, "eh:   frame %llx pc %llx\n", (unsigned long long)frame, (unsigned long long)(d.pc - base()));
            guest_ctx keep = after;             /* the handler may scribble on its context */
            uint32_t r = (uint32_t)bridged(c, &at, h, (uint64_t)&rec, frame, (uint64_t)&at, (uint64_t)&d);
            if (r == 0) return;                 /* continue execution */
            if (r != 1) rt_unhandled(c, &rec, "unexpected handler result");
            after = keep;
        }
        x = after;
    }
    rt_unhandled(c, &rec, "no handler found");
}

static _Noreturn void resume(cpu *c, guest_ctx *x) {
    /* find the live C frame of the function that contains the target address */
    guest_ctx up = *x; uint64_t data = 0, frame, pc = CTX_PC(x);
    const rtfn *f = rt_lookup(pc);
    if (f) rt_virtual_unwind(0, pc, f, &up, &data, &frame);
    for (rt_frame *r = c->frames; r && f; r = r->prev) {
        if (r->rsp + 8 != CTX_R(&up, 4)) continue;
        for (int i = 0; i < 16; i++) { c->r[i] = CTX_R(x, i); if (i >= 6) c->v[i] = CTX_V(x, i); }
        while (c->bridges && c->bridges->rsp < c->r[4]) c->bridges = c->bridges->prev;
        c->frames = r; c->resume = (uint32_t)(pc - base());
        if (rt_eh_log) fprintf(stderr, "eh: resume at %llx rsp %llx\n", (unsigned long long)(pc - base()), (unsigned long long)c->r[4]);
        rt_longjmp(r->jb);
    }
    rt_trap(c, (uint32_t)(pc - base()), "exception resumes in a function without a registered frame");
    abort();
}

void rt_unwind_ex(cpu *c, uint64_t target_frame, uint64_t target_ip, guest_exc *rec, uint64_t retval) {
    guest_ctx at, x, after; guest_exc own; const rtfn *fn;
    rt_capture(c, &at); x = at;
    if (!rec) { memset(&own, 0, sizeof own); own.code = 0xC0000027; own.address = CTX_PC(&at); rec = &own; }
    rec->flags |= 2 | (target_frame ? 0 : 4);   /* unwinding, exit unwind */
    while (next_frame(c, &x, &fn)) {
        dispatcher d = { .pc = CTX_PC(&x), .base = rt_module_base(CTX_PC(&x)), .fn = (uint64_t)fn, .target_ip = target_ip };
        after = x;
        uint64_t data = 0, frame, h = rt_virtual_unwind(2, d.pc, fn, &after, &data, &frame);
        int last = frame == target_frame;
        if (last) rec->flags |= 0x20;           /* target unwind */
        if (h) {
            guest_ctx current = x;
            d.frame = frame; d.ctx = (uint64_t)&current; d.handler = h; d.data = data;
            CTX_R(&x, 0) = retval;
            uint32_t r = (uint32_t)bridged(c, &x, h, (uint64_t)rec, frame, (uint64_t)&current, (uint64_t)&d);
            if (r != 1) rt_unhandled(c, rec, "unexpected handler result while unwinding");
        }
        if (last) {
            CTX_R(&x, 0) = retval; CTX_PC(&x) = target_ip;
            if (rec->code == 0x80000029)        /* consolidate: the callback runs the catch block and says where to go on */
                CTX_PC(&x) = bridged(c, &x, rec->info[0], (uint64_t)rec, 0, 0, 0);
            resume(c, &x);
        }
        x = after;
    }
    rt_unhandled(c, rec, "unwind target not found");
}

#if defined(__x86_64__) && defined(_WIN32)
__asm__(".globl rt_setjmp\nrt_setjmp:\nmov (%rsp),%rax\nmov %rax,(%rcx)\nlea 8(%rsp),%rax\nmov %rax,8(%rcx)\n"
"mov %rbx,16(%rcx)\nmov %rbp,24(%rcx)\nmov %rsi,32(%rcx)\nmov %rdi,40(%rcx)\nmov %r12,48(%rcx)\nmov %r13,56(%rcx)\nmov %r14,64(%rcx)\nmov %r15,72(%rcx)\n"
"movups %xmm6,80(%rcx)\nmovups %xmm7,96(%rcx)\nmovups %xmm8,112(%rcx)\nmovups %xmm9,128(%rcx)\nmovups %xmm10,144(%rcx)\n"
"movups %xmm11,160(%rcx)\nmovups %xmm12,176(%rcx)\nmovups %xmm13,192(%rcx)\nmovups %xmm14,208(%rcx)\nmovups %xmm15,224(%rcx)\nxor %eax,%eax\nret\n"
".globl rt_longjmp\nrt_longjmp:\nmov 16(%rcx),%rbx\nmov 24(%rcx),%rbp\nmov 32(%rcx),%rsi\nmov 40(%rcx),%rdi\nmov 48(%rcx),%r12\nmov 56(%rcx),%r13\nmov 64(%rcx),%r14\nmov 72(%rcx),%r15\n"
"movups 80(%rcx),%xmm6\nmovups 96(%rcx),%xmm7\nmovups 112(%rcx),%xmm8\nmovups 128(%rcx),%xmm9\nmovups 144(%rcx),%xmm10\n"
"movups 160(%rcx),%xmm11\nmovups 176(%rcx),%xmm12\nmovups 192(%rcx),%xmm13\nmovups 208(%rcx),%xmm14\nmovups 224(%rcx),%xmm15\n"
"mov 8(%rcx),%rsp\nmov $1,%eax\njmp *(%rcx)\n");
#elif defined(__aarch64__)
__asm__(".globl rt_setjmp\nrt_setjmp:\nmov x9,sp\nstp x30,x9,[x0]\nstp x19,x20,[x0,#16]\nstp x21,x22,[x0,#32]\nstp x23,x24,[x0,#48]\n"
"stp x25,x26,[x0,#64]\nstp x27,x28,[x0,#80]\nstr x29,[x0,#96]\nstp d8,d9,[x0,#112]\nstp d10,d11,[x0,#128]\nstp d12,d13,[x0,#144]\nstp d14,d15,[x0,#160]\nmov w0,#0\nret\n"
".globl rt_longjmp\nrt_longjmp:\nldp x30,x9,[x0]\nldp x19,x20,[x0,#16]\nldp x21,x22,[x0,#32]\nldp x23,x24,[x0,#48]\n"
"ldp x25,x26,[x0,#64]\nldp x27,x28,[x0,#80]\nldr x29,[x0,#96]\nldp d8,d9,[x0,#112]\nldp d10,d11,[x0,#128]\nldp d12,d13,[x0,#144]\nldp d14,d15,[x0,#160]\nmov sp,x9\nmov w0,#1\nret\n");
#endif
