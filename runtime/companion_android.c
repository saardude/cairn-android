/* The second screen: reads what the game knows and carries out what is tapped. Companion.java shows it.
 *
 * companion_tick() runs on the game's main thread, once per frame, from f_4b5b670. When the second screen is on it writes the values to a text
 * ("name=value" lines) about eight times a second; Java waits in read() until that text changes. Everything goes through il2cpp_runtime_invoke,
 * which catches the game's exceptions, or reads fields of objects that were checked to be alive. Taps are queued and carried out here too, through
 * the game's own checks. Off (the default until Java asks): one comparison per frame.
 * COMPANION_LOG=1 prints the text and the time it takes; 2 also hides the upper bars in the bag, to test that. Addresses are of game version 1.1.638. */
#include <jni.h>
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <time.h>
#include "shims.h"

/* ---------------------------------------------------------------- calling the game */
static u64 export_rva(const char *n) { for (const guest_export *e = guest_exports; e->name; e++) if (!strcmp(e->name, n)) return e->rva; fprintf(stderr, "companion: no %s\n", n); return 0; }
#define API(name, a, b, d, e) ({ static u64 at_; if (!at_) at_ = export_rva("il2cpp_" #name); at_ ? call_guest((u64)IMG + at_, (u64)(a), (u64)(b), (u64)(d), (u64)(e)) : 0; })
static u64 rd(u64 o, int at) { return o ? *(u64 *)(o + at) : 0; }
static int ri(u64 o, int at) { return o ? *(int *)(o + at) : 0; }
static float rf(u64 o, int at) { return o ? *(float *)(o + at) : 0; }
static int rb(u64 o, int at) { return o ? *(u8 *)(o + at) : 0; }
static u64 live(u64 o) { return o && *(u64 *)(o + 0x10) ? o : 0; }              /* a Unity object that was destroyed has no engine side */
static int count_of(u64 list) { return ri(list, 0x18); }

static u64 klass(const char *ns, const char *name) {
    u64 n = 0, *a = (u64 *)API(domain_get_assemblies, API(domain_get, 0, 0, 0, 0), &n, 0, 0);
    for (u64 i = 0; a && i < n; i++) { u64 k = API(class_from_name, API(assembly_get_image, a[i], 0, 0, 0), ns, name, 0); if (k) return k; }
    fprintf(stderr, "companion: no class %s.%s\n", ns, name); return 0;
}
static u64 method_at(u64 k, u32 rva) {                          /* by address: overloads cannot be told apart by name */
    for (u64 c = k; c; c = API(class_get_parent, c, 0, 0, 0)) { u64 it = 0, m; while ((m = API(class_get_methods, c, &it, 0, 0))) if (*(u64 *)m == (u64)IMG + rva) return m; }
    fprintf(stderr, "companion: no method at %x\n", rva); return 0;
}
static u64 invoke(u64 m, u32 rva, u64 self, void **args) {      /* 0 when it threw */
    u64 exc = 0, r = m ? API(runtime_invoke, m, self, args, &exc) : 0;
    if (exc) { static u32 told[64]; int i = 0; while (i < 64 && told[i] && told[i] != rva) i++; if (i < 64 && !told[i]) told[i] = rva, fprintf(stderr, "companion: %x threw %s\n", rva, (char *)API(class_get_name, API(object_get_class, exc, 0, 0, 0), 0, 0, 0)); return 0; }
    return r;
}
/* CALL(class, address, object, arguments...): boxed result */
#define CALL(k, rva, self, ...) ({ static u64 m_; static int tried_; if (!tried_) { tried_ = 1; m_ = (k) ? method_at((k), rva) : 0; } void *a_[] = { __VA_ARGS__ }; invoke(m_, rva, (self), a_); })
#define NONE (void *)0
static float as_f(u64 r, float other) { return r ? rf(r, 0x10) : other; }
static int as_i(u64 r, int other) { return r ? ri(r, 0x10) : other; }
static int as_b(u64 r) { return rb(r, 0x10); }

/* The game's managers: MoSingleton<T> keeps the one there is in a static field, GlobalUIs has the menus and huds (<in_uis>: where); anything else is
 * looked for in the scene now and then. */
typedef struct { const char *ns, *name; int in_uis; u64 k, field, type, obj, handle; double next; int tried; } thing;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static thing uis = {"", "GlobalUIs"}, hud = {"", "GameHud", 0x70}, camp_menu = {"", "BivouacMenu", 0x98}, clock_ = {"", "TimeManager"}, weather = {"", "WeatherManager"}, pawns = {"", "PawnManager"}, far = {"", "EagleEyeUI"},
    items = {"TheGameBakers.Cairn", "InventoryManager"}, camp = {"TheGameBakers.Cairn", "BivouacManager"};
static u64 the(thing *t) {
    if (!t->tried) {
        t->tried = 1; if (!(t->k = klass(t->ns, t->name))) return 0;
        for (u64 p = API(class_get_parent, t->k, 0, 0, 0); p; p = API(class_get_parent, p, 0, 0, 0)) if (!strncmp((char *)API(class_get_name, p, 0, 0, 0), "MoSingleton", 11)) { API(runtime_class_init, p, 0, 0, 0); t->field = API(class_get_field_from_name, p, "_instance", 0, 0); break; }
        if (getenv("COMPANION_LOG")) fprintf(stderr, "companion: %s %s\n", t->name, t->field ? "is a singleton" : "is looked for in the scene");
    }
    if (!t->k) return 0;
    if (t->in_uis) return live(rd(the(&uis), t->in_uis));
    if (t->field) { u64 o = 0; API(field_static_get_value, t->field, &o, 0, 0); return live(o); }
    if (t->obj) { if (live(t->obj)) return t->obj; API(gchandle_free, t->handle, 0, 0, 0); t->obj = 0; }
    double n = now_s(); if (n < t->next) return 0; t->next = n + 2;
    static u64 object; if (!object) object = klass("UnityEngine", "Object");
    int inactive = 1; u64 type = API(type_get_object, API(class_get_type, t->k, 0, 0, 0), 0, 0, 0), o = live(CALL(object, 0x4aa15b0, 0, (void *)type, &inactive));
    if (o) { t->handle = API(gchandle_new, o, 0, 0, 0); t->obj = o; }
    return o;
}
static int opened(u64 menu) { return menu && rd(menu, 0x20) && ri(rd(menu, 0x20), 0x50) == 1; }
static u64 class_of(thing *t) { return t->k; }
static u64 named(u64 *slot, const char *ns, const char *name) { if (!*slot) { *slot = klass(ns, name); if (!*slot) *slot = 1; } return *slot == 1 ? 0 : *slot; }

/* ---------------------------------------------------------------- what Java gets */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char text[2][65536]; static int len[2], shown; static volatile u32 version; static volatile int want; static volatile double asked;
static float *path; static int npath;
static struct { int kind, a, b; } todo[16]; static volatile u32 put_, got_;
static struct { int want, uid, w, h; u32 *px; } icon;
static char *out; static int used;
static void say(const char *f, ...) { va_list v; va_start(v, f); int n = vsnprintf(out + used, sizeof text[0] - used, f, v); va_end(v); if (n > 0 && used + n < (int)sizeof text[0] - 1) used += n; else out[used] = 0; }
static void utf8(u64 s, char *o, int room) {                    /* an il2cpp string; what separates fields becomes a space */
    int n = ri(s, 0x10), k = 0; const u16 *p = (void *)(s + 0x14);
    for (int i = 0; s && i < n && k < room - 5; i++) {
        u32 c = p[i]; if (c >= 0xd800 && c < 0xdc00 && i + 1 < n) c = 0x10000 + ((c - 0xd800) << 10) + (p[++i] - 0xdc00);
        if (c < 32 || c == '|') c = ' ';
        if (c < 128) o[k++] = c; else if (c < 0x800) { o[k++] = 0xc0 | c >> 6; o[k++] = 0x80 | (c & 63); }
        else if (c < 0x10000) { o[k++] = 0xe0 | c >> 12; o[k++] = 0x80 | (c >> 6 & 63); o[k++] = 0x80 | (c & 63); }
        else { o[k++] = 0xf0 | c >> 18; o[k++] = 0x80 | (c >> 12 & 63); o[k++] = 0x80 | (c >> 6 & 63); o[k++] = 0x80 | (c & 63); }
    }
    o[k] = 0;
}
static void loc_text(u64 key, char *o, int room) {              /* a ParametrizedLocKey (a class: number at 0x10) in the player's language, from the game's own texts */
    static u64 k, field; static int tried; u64 m = 0; *o = 0; if (!key) return;
    if (!tried) {
        tried = 1; k = klass("TGBTools.Localization", "LocalizationManager");
        for (u64 p = k ? API(class_get_parent, k, 0, 0, 0) : 0; p && !field; p = API(class_get_parent, p, 0, 0, 0)) { u64 it = 0, f; API(runtime_class_init, p, 0, 0, 0); while ((f = API(class_get_fields, p, &it, 0, 0))) if (strcasestr((char *)API(field_get_name, f, 0, 0, 0), "instance") && (API(field_get_flags, f, 0, 0, 0) & 16)) { field = f; break; } }
    }
    if (field) API(field_static_get_value, field, &m, 0, 0);
    int id = ri(key, 0x10); if (m) utf8(CALL(k, 0x3eee6a0, m, &id), o, room);
}

/* ---------------------------------------------------------------- reading */
enum { WANT = 1, WANT_BAG = 2, WANT_ROUTE = 4, WANT_CAMP = 8, WANT_CLEAN = 16, WANT_PICTURE = 32 };
void picture_set(int level); int picture_text(char *to, int size);        /* picture.h */
static u64 survival_k, fingers_k, cross_k, harness_k, item_k, data_k, action_k, switcher_k;

static void read_vitals(u64 h) {
    u64 s = live(rd(h, 0x60)), k = named(&survival_k, "", "SurvivalManager"); if (!s || !k) return;
    say("hp=%.3f\nvital=%.3f\nfood=%.3f\nwater=%.3f\nwarm=%.3f\n", as_f(CALL(k, 0x3339df0, s, NONE), -1), as_f(CALL(k, 0x3339c00, s, NONE), -1), as_f(CALL(k, 0x3339f30, s, NONE), -1), as_f(CALL(k, 0x3339f60, s, NONE), -1), as_f(CALL(k, 0x3339f90, s, NONE), -1));
    say("warn=%d%d%d%d\ncrit=%d%d%d%d\n", as_b(CALL(k, 0x3339940, s, NONE)), as_b(CALL(k, 0x3339f40, s, NONE)), as_b(CALL(k, 0x3339f70, s, NONE)), as_b(CALL(k, 0x3339fa0, s, NONE)),
        as_b(CALL(k, 0x3339950, s, NONE)), as_b(CALL(k, 0x3339f50, s, NONE)), as_b(CALL(k, 0x3339f80, s, NONE)), as_b(CALL(k, 0x3339fb0, s, NONE)));
    u64 f = rd(s, 0xc0), fk = named(&fingers_k, "", "FingersState"); if (!f || !fk) return;
    say("fingers=");
    for (int i = 0; i < 10; i++) say("%s%.2f:%d", i ? "," : "", as_f(CALL(fk, 0x3330d40, f, &i), -1), as_b(CALL(fk, 0x3330700, f, &i)));
    say("\ntape=%d\n", as_b(CALL(fk, 0x33305d0, f, NONE)));
}
static void read_sky(void) {
    u64 t = the(&clock_), w = the(&weather);
    if (t) { float day01 = 0; int days = 0; CALL(class_of(&clock_), 0x36d0200, 0, &days, &day01); int m = day01 * 1440; say("day=%d\ntime=%02d:%02d\n", days, m / 60 % 24, m % 60); }
    if (w) say("baro=%.2f\nsky=%d\nfelt=%.0f\n", as_f(CALL(class_of(&weather), 0x3516ec0, 0, NONE), -1), as_i(CALL(class_of(&weather), 0x350e4b0, 0, NONE), 0), as_f(CALL(class_of(&weather), 0x350d760, 0, NONE), 0));
}
static void read_actions(u64 h) {                               /* the quick menu: what is allowed now and how many are left */
    u64 c = live(rd(rd(h, 0x30), 0x30)), k = named(&cross_k, "TheGameBakers.Cairn.UI", "CrossMenuUI"); if (!c || !k) return;
    say("quick=");
    for (int i = 1; i <= 9; i++) say("%s%d:%d", i > 1 ? "," : "", as_b(CALL(k, 0x3d8ec90, c, &i)), as_i(CALL(k, 0x3d8f100, c, &i), -1));
    say("\n");
}
static void read_rope(u64 h) {
    u64 p = the(&pawns), climber = live(rd(p, 0x58)), harness = live(rd(climber, 0x38)), k = named(&harness_k, "", "Harness"); int one = 1;
    if (harness && k && as_b(CALL(k, 0x3bfd7a0, harness, &one))) { say("rope=%.0f\n", as_f(CALL(k, 0x3bfeaf0, harness, NONE), -1)); u64 line = live(rd(harness, 0x50)); if (line) say("placed=%d\n", count_of(rd(line, 0x50))); }
    u64 bot = live(rd(rd(h, 0x30), 0x28)); if (bot) say("bot=%d\n", ri(bot, 0x128));
}
static void read_supplies(void) {
    u64 m = the(&items); if (!m) return; u64 k = class_of(&items);
    say("broken=%d\ntapes=%d\nmarkers=%d\n", as_i(CALL(k, 0x3ae8bd0, m, NONE), -1), as_i(CALL(k, 0x3adefc0, m, NONE), -1), rb(m, 0xb8));
}
static u64 section_k;
static u64 bag_section(void) { named(&section_k, "TheGameBakers.Cairn.UI", "BagInventorySection"); return section_k == 1 ? 0 : live(rd(live(rd(the(&uis), 0x68)), 0x80)); }      /* the one in the bag menu: there are more */
static u64 the_bag(void) { u64 m = the(&items); return m && rb(m, 0xb9) ? rd(rd(m, 0xb0), 0x30) : 0; }
static u64 bag_item(int uid) { u64 l = rd(the_bag(), 0xc8), a = rd(l, 0x10); for (int i = 0; a && i < count_of(l); i++) { u64 d = rd(rd(a, 0x20 + 8 * i), 0x38); if (d && *(u16 *)(d + 0x5e) == uid) return d; } return 0; }
static u64 item_action(int n) { u64 u = bag_section(), l = rd(u, 0x190), a = rd(l, 0x10); return a && n < count_of(l) ? rd(a, 0x20 + 8 * n) : 0; }
static void read_bag(void) {
    u64 b = the_bag(), g = rd(b, 0x78), l = rd(b, 0xc8), a = rd(l, 0x10), k = named(&item_k, "", "InventoryItem"); if (!g || !a || !k) return;
    int h = ri(g, 0x14), w = ri(g, 0x18), n = count_of(l); u64 preset = rd(b, 0xc0), rows = rd(g, 0x60);
    say("bag=%d,%d,%d,%d,%d,%d\nrows=", w, h, ri(g, 0x38), ri(g, 0x50), ri(g, 0x1c), ri(g, 0x20));
    for (int i = 0; rows && i < ri(rows, 0x18) && i < 64; i++) say("%s%d:%d", i ? "," : "", ri(rows, 0x20 + 8 * i), ri(rows, 0x24 + 8 * i));     /* the first and last column of each row */
    say("\n");
    u64 ui = bag_section(); int open = ui && rb(ui, 0x16b) && the(&far) && as_b(CALL(class_of(&far), 0x37661c0, the(&far), NONE));
    say("bagopen=%d\nmoving=%d\n", open, ui ? rb(ui, 0x16c) : 0);
    for (int i = 0; i < n && i < 120; i++) {
        u64 e = rd(a, 0x20 + 8 * i), d = rd(e, 0x38), it = rd(d, 0x48); if (!it) continue;
        u64 size = preset ? CALL(k, 0x3576ef0, it, (void *)preset) : 0; static struct { int kind; double at; char name[200], about[900]; } known[64]; static int next_; int kind = ri(it, 0x10), z = 0; double t = now_s();
        while (z < 64 && known[z].at && known[z].kind != kind) z++; if (z == 64) z = next_++ % 64, known[z].at = 0;
        if (!known[z].at || t - known[z].at > 60) { known[z].kind = kind; known[z].at = t; loc_text(CALL(k, 0x3577090, it, (void *)d), known[z].name, sizeof known[z].name); loc_text(CALL(k, 0x35770e0, it, (void *)d), known[z].about, sizeof known[z].about); }
        say("item=%d|%.3f|%.3f|%.1f|%.3f|%.3f|%d|%d|%s|%s|", *(u16 *)(d + 0x5e), rf(e, 0x28), rf(e, 0x2c), rf(e, 0x30), rf(size, 0x10), rf(size, 0x14), ri(d, 0x58), kind, known[z].name, known[z].about);
        if (open) for (int q = 0; q < 16; q++) {                /* use, compost, fill the flask...: the game says which of them this item allows */
            u64 x = item_action(q); if (!x) break; u64 xk = API(object_get_class, x, 0, 0, 0), m = API(class_get_method_from_name, xk, "CanExecute", 3, 0); u16 uid = *(u16 *)(d + 0x5e); u8 any = 0; void *args[] = { (void *)it, &uid, &any };
            if (as_b(invoke(m, 0xca, x, args))) say("%d:%s,", q, (char *)API(class_get_name, xk, 0, 0, 0));
        }
        say("\n");
    }
}
static void read_camp(void) {
    u64 c = the(&camp); int in = c && rb(c, 0x50); say("camp=%d\n", in); if (!in) return;
    u64 m = the(&camp_menu); if (!opened(m) || as_b(CALL(class_of(&camp_menu), 0x372d300, m, NONE))) return;       /* not up yet, or busy with cooking, sleeping... */
    say("cando="); for (int i = 1; i <= 11; i++) say("%d", as_b(CALL(class_of(&camp_menu), 0x3730b60, m, &i))); say("\n");
}
/* The recorded path as numbers: per piece its type, how many points, saves and falls, then x, y, z and the way the climber faced */
typedef struct { u64 data; int n, step; } list;
static list list_of(u64 l, const char *name) {
    static struct { const char *name; int value, size; } seen[4]; int i = 0; u64 a = rd(l, 0x10); list r = { a ? a + 0x20 : 0, a ? count_of(l) : 0, 8 };
    for (; i < 4 && seen[i].name && seen[i].name != name; i++) ;
    if (i < 4 && !seen[i].name) { u64 k = klass("", name); seen[i].name = name; seen[i].value = k && (u8)API(class_is_valuetype, k, 0, 0, 0); seen[i].size = seen[i].value ? (int)API(class_array_element_size, k, 0, 0, 0) : 8; }
    if (i < 4 && seen[i].value) r.step = seen[i].size; else r.step = -8;
    return r;
}
static float *point_of(list *l, int i) { u64 p = l->data + (u64)i * (l->step < 0 ? 8 : l->step); return l->step > 0 ? (float *)p : *(u64 *)p ? (float *)(*(u64 *)p + 0x10) : 0; }
static void read_path(void) {
    static double next; double n = now_s(); if (n < next) return; next = n + 1.5;
    u64 p = the(&pawns), rec = live(rd(live(rd(p, 0x48)), 0x248)), route = rd(rec, 0x60), l = rd(route, 0x20), a = rd(l, 0x10), current = rd(route, 0x18);
    enum { MOST = 400, POINTS = 24000 }; int count = a ? count_of(l) : 0, from = count > MOST ? count - MOST : 0, o = 0, total = 0;
    for (int i = from; i < count; i++) total += count_of(rd(rd(a, 0x20 + 8 * i), 0x58));
    int skip = 1 + total / (POINTS / 8); float *v = malloc((POINTS + (MOST + 1) * (6 + 3 * 64)) * sizeof *v * 2); int room = (POINTS + (MOST + 1) * (6 + 3 * 64)) * 2;
    int last_is_current = 0; if (count && rd(a, 0x20 + 8 * (count - 1)) == current) last_is_current = 1;
    for (int i = from; i < count + (current && !last_is_current); i++) {
        u64 s = i < count ? rd(a, 0x20 + 8 * i) : current; if (!s) continue;
        list pts = list_of(rd(s, 0x58), "PathEventData"), sv = list_of(rd(s, 0x70), "PathEventSave"), fall = list_of(rd(s, 0x80), "PathEventDamage"); if (sv.n > 32) sv.n = 32; if (fall.n > 32) fall.n = 32;
        int head = o, np = 0; if (o + 6 + pts.n * 6 + 192 > room) break; o += 6;
        for (int j = 0; j < pts.n; j += (j + skip < pts.n || j == pts.n - 1) ? skip : pts.n - 1 - j) { float *q = point_of(&pts, j); if (q) { memcpy(v + o, q, 24); o += 6; np++; } }
        int ns = 0, nf = 0; for (int j = 0; j < sv.n; j++) { float *q = point_of(&sv, j); if (q) { memcpy(v + o, q, 12); o += 3; ns++; } } for (int j = 0; j < fall.n; j++) { float *q = point_of(&fall, j); if (q && *(int *)(q + 3) == 1) { memcpy(v + o, q, 12); o += 3; nf++; } }
        v[head] = ri(s, 0x18); v[head + 1] = ri(s, 0x10); v[head + 2] = np; v[head + 3] = ns; v[head + 4] = nf; v[head + 5] = s == current;
    }
    pthread_mutex_lock(&lock); free(path); path = v; npath = o; pthread_mutex_unlock(&lock);
    say("path=%d,%d\n", o, count);
    if (rec) { u64 k = API(object_get_class, rec, 0, 0, 0); say("walked=%.0f\n", as_f(CALL(k, 0x2f9f5d0, rec, NONE), -1)); }
}
static int in_menu;
static void read_where(void) {                                  /* which screen fits what the player is doing */
    u64 p = the(&pawns), sw = live(rd(p, 0x48)), f = the(&far), k = class_of(&far); say("mode=%d\n", sw ? ri(sw, 0x27c) : 0);
    in_menu = f && as_b(CALL(k, 0x37661c0, f, NONE)); if (f) say("far=%d\nmenu=%d\npause=%d\n", as_b(CALL(k, 0x3760370, f, NONE)), in_menu, as_b(CALL(k, 0x3766120, f, NONE)));
}

/* The clean upper screen: health, food, water, warmth and the rope, which are on this screen, get size zero up there. Not while the bag or the camp is
 * open (the bars show what eating will do), and never the stamina warning, the boosts or the Climbot's prompts. */
static void clean(u64 h, int on) {
    static u64 part_k, tr_k; static int was; if (!on && !was) return; was = on;
    u64 st = live(rd(h, 0x40)), parts[3] = { rd(st, 0x28), rd(st, 0x30), rd(h, 0x38) }; float size[3] = { !on, !on, !on };
    named(&part_k, "UnityEngine", "Component"); named(&tr_k, "UnityEngine", "Transform");
    for (int i = 0; i < 3; i++) if (live(parts[i])) { u64 t = live(CALL(part_k, 0x4a90dc0, parts[i], NONE)); if (t) CALL(tr_k, 0x4ab2440, t, size); }
}

/* ---------------------------------------------------------------- pictures of items, from the running game: none are shipped */
static u64 object_new(u64 k) { return API(object_new, k, 0, 0, 0); }
static void read_icon(void) {
    static u64 sprite_k, texture_k, tex2d_k, rt_k, gfx_k, object_k; int uid = icon.want, w = 0, h = 0; u32 *px = 0; u64 d = bag_item(uid), it = rd(d, 0x48), k = named(&item_k, "", "InventoryItem"); u8 yes = 1;
    named(&sprite_k, "UnityEngine", "Sprite"); named(&texture_k, "UnityEngine", "Texture"); named(&tex2d_k, "UnityEngine", "Texture2D"); named(&rt_k, "UnityEngine", "RenderTexture"); named(&gfx_k, "UnityEngine", "Graphics"); named(&object_k, "UnityEngine", "Object");
    u64 s = it ? live(CALL(k, 0x3577220, it, (void *)d, &yes)) : 0, t = s ? live(CALL(sprite_k, 0x49ec640, s, NONE)) : 0, r = t ? CALL(sprite_k, 0x49ecd30, s, NONE) : 0;
    if (r) {
        float x = rf(r, 0x10), y = rf(r, 0x14), rw = rf(r, 0x18), rh = rf(r, 0x1c), tw = as_i(CALL(texture_k, 0x4a5e570, t, NONE), 1), th = as_i(CALL(texture_k, 0x4a5e630, t, NONE), 1), big = rw > rh ? rw : rh, z = big > 256 ? 256 / big : 1;
        w = rw * z + .5f; h = rh * z + .5f; int zero = 0; if (w < 1) w = 1; if (h < 1) h = 1;
        float scale[2] = { rw / tw, rh / th }, from[2] = { x / tw, y / th }, all[4] = { 0, 0, w, h };
        u64 rt = CALL(rt_k, 0x4a76690, 0, &w, &h, &zero), before = CALL(rt_k, 0x4a729d0, 0, NONE);
        if (rt) {
            CALL(gfx_k, 0x4a14820, 0, (void *)t, (void *)rt, scale, from); CALL(rt_k, 0x4a72a50, 0, (void *)rt);
            u64 copy = object_new(tex2d_k); CALL(tex2d_k, 0x4a64870, copy, &w, &h);
            if (live(copy)) {
                CALL(tex2d_k, 0x4a65d30, copy, all, &zero, &zero); u64 a = CALL(tex2d_k, 0x4a63150, copy, NONE);
                if (a && ri(a, 0x18) == w * h) { px = malloc(w * h * 4); u32 *q = (void *)(a + 0x20); for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { u32 c = q[(h - 1 - j) * w + i]; px[j * w + i] = (c & 0xff00ff00) | (c & 255) << 16 | (c >> 16 & 255); } }
                CALL(object_k, 0x4aa09a0, 0, (void *)copy);
            }
            CALL(rt_k, 0x4a72a50, 0, (void *)before); CALL(rt_k, 0x4a73bf0, 0, (void *)rt);
        }
    }
    if (getenv("COMPANION_LOG")) fprintf(stderr, "companion: icon %d: %d x %d %s\n", uid, w, h, px ? "" : "missing");
    pthread_mutex_lock(&lock); free(icon.px); icon.px = px; icon.w = px ? w : 0; icon.h = px ? h : 0; icon.uid = uid; icon.want = -1; pthread_mutex_unlock(&lock);
}

/* ---------------------------------------------------------------- taps */
enum { QUICK = 1, SORT, SHAKE, ITEM, CAMP, PICTURE };
static void act(int kind, int a, int b) {
    if (kind == PICTURE) { picture_set(a); return; }
    u64 h = the(&hud); int done = 0;
    if (kind == QUICK) { u64 c = live(rd(rd(h, 0x30), 0x30)), k = named(&cross_k, "TheGameBakers.Cairn.UI", "CrossMenuUI"); if (c && k && a >= 1 && a <= 9 && as_b(CALL(k, 0x3d8ec90, c, &a))) { CALL(k, 0x3d8eab0, c, &a); done = 1; } }
    else if (kind == SORT || kind == SHAKE) { u64 u = bag_section(), f = the(&far); if (u && f && as_b(CALL(class_of(&far), 0x37661c0, f, NONE)) && !as_b(CALL(section_k, 0x3d4e450, u, NONE)) && rb(u, kind == SORT ? 0x168 : 0x169)) { if (kind == SORT) CALL(section_k, 0x3d51920, u, NONE); else CALL(section_k, 0x3d4ee80, u, NONE); done = 1; } }
    else if (kind == ITEM) {
        u64 d = bag_item(a), it = rd(d, 0x48), x = item_action(b), f = the(&far); u16 uid = a; u8 any = 0; void *args[] = { (void *)it, &uid, &any };
        if (it && x && f && as_b(CALL(class_of(&far), 0x37661c0, f, NONE))) { u64 xk = API(object_get_class, x, 0, 0, 0); if (as_b(invoke(API(class_get_method_from_name, xk, "CanExecute", 3, 0), 0xca, x, args))) { invoke(API(class_get_method_from_name, xk, "Execute", 2, 0), 0xe, x, args); done = 1; } }
    }
    else if (kind == CAMP) { u64 c = the(&camp), m = the(&camp_menu); if (c && opened(m) && rb(c, 0x50) && !as_b(CALL(class_of(&camp_menu), 0x372d300, m, NONE)) && as_b(CALL(class_of(&camp_menu), 0x3730b60, m, &a))) { CALL(class_of(&camp_menu), 0x3730ed0, m, &a); done = 1; } }
    fprintf(stderr, "companion: tap %d %d %d %s\n", kind, a, b, done ? "done" : "refused by the game");
}

void companion_tick(void) {
    if (!want) return;
    static double next; static int log = -1; double n = now_s(); if (log < 0) log = getenv("COMPANION_LOG") ? atoi(getenv("COMPANION_LOG")) : 0;
    if (n - asked > 3) { want = 0; clean(the(&hud), 0); return; }                    /* Java is gone or asleep */
    while (got_ != __atomic_load_n(&put_, __ATOMIC_ACQUIRE)) { int i = got_ % 16; act(todo[i].kind, todo[i].a, todo[i].b); got_++; next = 0; }
    if (icon.want > 0) read_icon();
    if (n < next) return; next = n + .12;
    int w = want, back = !shown; out = text[back]; used = 0; out[0] = 0;
    u64 h = the(&hud); if (!live(rd(the(&pawns), 0x48)) || !rb(the(&items), 0xb9)) h = 0; say("game=%d\n", h != 0); if (w & WANT_PICTURE) { char t[200]; picture_text(t, sizeof t); say("%s", t); }       /* the title screen has a hud too, with nothing in it */
    if (h) { read_where(); read_vitals(h); read_sky(); read_actions(h); read_rope(h); read_supplies(); read_camp(); if (w & WANT_BAG) read_bag(); if (w & WANT_ROUTE) read_path(); clean(h, (w & WANT_CLEAN) && (log > 1 || (!in_menu && !rb(the(&camp), 0x50)))); }
    int same = used == len[shown] && !memcmp(out, text[shown], used);
    if (!same) { pthread_mutex_lock(&lock); len[back] = used; shown = back; pthread_mutex_unlock(&lock); __atomic_fetch_add(&version, 1, __ATOMIC_SEQ_CST); futex_wake(&version, 1 << 30); }
    if (log) { static double sum, worst, said; static int times; double t = now_s() - n; sum += t; times++; if (t > worst) worst = t; if (n - said > 5) { fprintf(stderr, "companion: %.2f ms on average, %.2f at most\n%s", sum / times * 1e3, worst * 1e3, text[shown]); sum = worst = times = 0; said = n; } }
}

/* ---------------------------------------------------------------- for Companion.java, on its own thread */
/* Waits until the values changed since the last call, or <ms>. flags: WANT... ; null when nothing changed */
JNIEXPORT jbyteArray JNICALL Java_org_cairnport_game_Companion_read(JNIEnv *env, jclass cls, jint flags, jint ms) {
    static u32 seen; asked = now_s(); want = flags; u32 v = __atomic_load_n(&version, __ATOMIC_SEQ_CST);
    if (v == seen) { futex_wait(&version, v, ms); asked = now_s(); if ((v = __atomic_load_n(&version, __ATOMIC_SEQ_CST)) == seen) return 0; }
    seen = v; static jbyte copy[sizeof text[0]]; pthread_mutex_lock(&lock); int n = len[shown]; memcpy(copy, text[shown], n); pthread_mutex_unlock(&lock);
    jbyteArray a = (*env)->NewByteArray(env, n); if (a) (*env)->SetByteArrayRegion(env, a, 0, n, copy); return a;
}
JNIEXPORT void JNICALL Java_org_cairnport_game_Companion_tap(JNIEnv *env, jclass cls, jint kind, jint a, jint b) {        /* from one thread only */
    if (put_ - __atomic_load_n(&got_, __ATOMIC_ACQUIRE) >= 16) return; int i = put_ % 16; todo[i].kind = kind; todo[i].a = a; todo[i].b = b; __atomic_fetch_add(&put_, 1, __ATOMIC_RELEASE);
}
JNIEXPORT jfloatArray JNICALL Java_org_cairnport_game_Companion_path(JNIEnv *env, jclass cls) {
    pthread_mutex_lock(&lock); jfloatArray a = (*env)->NewFloatArray(env, npath); if (a && npath) (*env)->SetFloatArrayRegion(env, a, 0, npath, path); pthread_mutex_unlock(&lock); return a;
}
/* The picture of an item in the bag: width, height, pixels. The first call asks for it and returns null; one without a picture gives 0, 0. */
JNIEXPORT jintArray JNICALL Java_org_cairnport_game_Companion_icon(JNIEnv *env, jclass cls, jint uid) {
    jintArray a = 0; pthread_mutex_lock(&lock);
    if (icon.uid == uid && icon.want <= 0) { jint d[2] = { icon.w, icon.h }; int n = icon.w * icon.h; if ((a = (*env)->NewIntArray(env, 2 + n))) { (*env)->SetIntArrayRegion(env, a, 0, 2, d); if (n) (*env)->SetIntArrayRegion(env, a, 2, n, (jint *)icon.px); } icon.uid = 0; }
    else if (icon.want <= 0) { icon.uid = 0; icon.want = uid; }
    pthread_mutex_unlock(&lock); return a;
}
