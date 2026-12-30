/* The game's code is 220 MB in a file. With the device's memory full, Android reads a part of it only when it is first run, and drops it again: the main thread was seen
 * waiting for the storage in the middle of plain sums. One quiet thread reads all of it ahead, and touches it again every 15 seconds so that it stays.
 * CAIRN_CODE=0 leaves it alone. Included by game_patches.c. */
#include <dlfcn.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
static double k_now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static long k_faults(void) { struct rusage u; getrusage(RUSAGE_SELF, &u); return u.ru_majflt; }
static void *k_keep(void *x) {
    (void)x; pthread_setname_np(pthread_self(), "KeepCode"); setpriority(PRIO_PROCESS, gettid(), 10); Dl_info own; const char *lib = dladdr((void *)k_keep, &own) && own.dli_fname ? strrchr(own.dli_fname, '/') : 0; if (!lib) return 0;
    for (int round = 0;; round++, sleep(15)) {
        FILE *f = fopen("/proc/self/maps", "r"); if (!f) return 0; char l[600]; unsigned long all = 0; volatile uint8_t sum = 0; double t = k_now();
        while (fgets(l, sizeof l, f)) { unsigned long from, to; char how[8]; if (!strstr(l, lib) || sscanf(l, "%lx-%lx %7s", &from, &to, how) != 3 || how[0] != 'r' || how[2] != 'x') continue;
            if (!round) for (unsigned long a = from; a < to; a += 4 << 20) { madvise((void *)a, to - a < 4 << 20 ? to - a : 4 << 20, MADV_WILLNEED); usleep(4000); }
            for (unsigned long a = from; a < to; a += 4096) { sum += *(volatile uint8_t *)a; if (!(++all & 4095)) usleep(500); } }
        fclose(f); if (round < 2 || round % 20 == 0) fprintf(stderr, "code: %lu MB kept at hand, %.0f ms, %ld waits for storage so far\n", all >> 8, (k_now() - t) * 1e3, k_faults());
    }
}
static void keep_code_tick(void) {
    static int first; if (first) return; first = 1; const char *e = getenv("CAIRN_CODE"); if (e && !atoi(e)) return;
    pthread_t t; if (!pthread_create(&t, 0, k_keep, 0)) pthread_detach(t);
}
