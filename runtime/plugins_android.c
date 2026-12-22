/* Stand-ins for the plugins that ship with the game as Windows DLLs. Until the real ones run, every function does nothing and
 * answers zero (false, null, 0.0), which most of the game's code takes as "not available". */
#include "host_android.h"
#include <pthread.h>
#include <strings.h>
/* pad: DualSense triggers and lights. The game calls it for every controller; without it, climbing a rope throws in every frame and never starts. */
enum { MAX = 4096 };
static const char *const plugins[] = { "steam_api64", "akunitysoundengine", "liboni", "pad", 0 };
static struct { char *name; int plugin; unsigned calls; } fns[MAX]; static int nfns;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct { const char *name; uint64_t value; } answers[] = {{ 0, 0 }};     /* functions that need another answer than zero */

uint64_t plugin_open(const char *file) { uint64_t h = module_open(file); if (h) return h; for (int i = 0; plugins[i]; i++) if (!strcasecmp(file, plugins[i])) return PLUGIN_BASE + 0x100000 + 16 * i; return 0; }
uint64_t plugin_find(uint64_t handle, const char *name) {
    if (handle - (uint64_t)IMG < img_size) return module_find(handle, name);
    uint64_t p = (handle - PLUGIN_BASE - 0x100000) / 16; if (handle < PLUGIN_BASE + 0x100000 || p > 15) return 0;
    pthread_mutex_lock(&lock); int i = 0; while (i < nfns && (fns[i].plugin != (int)p || strcmp(fns[i].name, name))) i++;
    if (i == nfns) { if (nfns == MAX) abort(); fns[i].name = strdup(name); fns[i].plugin = p; nfns++; }
    pthread_mutex_unlock(&lock); return PLUGIN_BASE + 16 * i;
}
void plugin_call(cpu *c, uint64_t target) {
    uint64_t i = (target - PLUGIN_BASE) / 16; if (i >= (uint64_t)nfns) die(c, "call to an unknown plugin function", target);
    if (!__atomic_fetch_add(&fns[i].calls, 1, __ATOMIC_RELAXED)) fprintf(stderr, "plugin stand-in: %s %s(%llx, %llx, %llx, %llx)\n", plugins[fns[i].plugin], fns[i].name, (long long)c->r[1], (long long)c->r[2], (long long)c->r[8], (long long)c->r[9]);
    c->r[0] = 0; memset(&c->v[0], 0, sizeof c->v[0]);
    for (int k = 0; answers[k].name; k++) if (!strcmp(answers[k].name, fns[i].name)) c->r[0] = answers[k].value;
}
