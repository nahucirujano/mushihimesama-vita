// Extra iOS functions and data imported by Bug Princess (not used by Deathsmiles).
// C++ runtime, mach time, stdio, extra Objective-C runtime calls, CoreFoundation constants, keychain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <psp2/rtc.h>
#include <kubridge.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/io/fcntl.h>
#include "objc.h"

// ---------------- C++ runtime ----------------
static void *ios_new(uint32_t n) { void *p = malloc(n ? n : 1); if (!p) dslog("[RAM-bound] [error] operator new(%u): out of memory [memory exhaustion]", n); return p; }
static void ios_delete(void *p) { free(p); }
static int ios_cxa_atexit(void (*f)(void *), void *arg, void *dso) { return 0; }   // global destructors: the game never exits
static void ios_cxa_pure_virtual(void) { dslog("[CPU-bound] [error] pure virtual function called"); dslog_flush(); for (;;) sceKernelDelayThread(1000000); }
static void ios_terminate(void) { dslog("[CPU-bound] [error] std::terminate called (C++ exception not handled)"); dslog_flush(); for (;;) sceKernelDelayThread(1000000); }
static void *ios_cxa_begin_catch(void *e) { dslog("[warning] __cxa_begin_catch called (C++ exception)"); return e; }
static void ios_unwind_resume(void *e) { dslog("[CPU-bound] [error] _Unwind_SjLj_Resume: C++ exception thrown; exceptions are not supported"); dslog_flush(); for (;;) sceKernelDelayThread(1000000); }
static int ios_personality(void) { return 0; }
static uint32_t g_typeinfo_vtbl[2][16];   // __cxxabiv1 typeinfo vtables (only used for RTTI/exceptions)

// ---------------- mach time ----------------
// mach_absolute_time in nanoseconds, timebase 1/1
static uint64_t ios_mach_absolute_time(void) { return sceKernelGetProcessTimeWide() * 1000ull; }
static int ios_mach_timebase_info(uint32_t *tb) { tb[0] = 1; tb[1] = 1; return 0; }
static int ios_host_info(uint32_t host, int flavor, int *info, uint32_t *count) {
  // HOST_BASIC_INFO (1): max_cpus, avail_cpus, memory_size, cpu_type, cpu_subtype, ...
  if (flavor == 1 && info && count && *count >= 5) { info[0] = 1; info[1] = 1; info[2] = 512 << 20; info[3] = 12; info[4] = 9; return 0; }
  return 5;   // KERN_FAILURE
}
static int g_mb_cur_max = 1;

// ---------------- stdio: to the log ----------------
char *ns_vformat(const char *fmt, va_list ap);
static int ios_printf(const char *fmt, ...) {
  va_list ap; va_start(ap, fmt); char *t = ns_vformat(fmt, ap); va_end(ap);
  int n = strlen(t); while (n && (t[n - 1] == '\n' || t[n - 1] == '\r')) t[--n] = 0;
  if (n) dslogv("game printf: %s", t);
  free(t); return n;
}
static int ios_puts(const char *s) { dslogv("game puts: %s", s ? s : ""); return 1; }
static int ios_vsprintf(char *dst, const char *fmt, va_list ap) {
  char *t = ns_vformat(fmt, ap); int r = strlen(t); memcpy(dst, t, r + 1); free(t); return r;
}

// ---------------- float conversions (softfp) ----------------
SOFTFP static uint64_t ios_fixunssfdi(float x) { return x <= 0 ? 0 : (uint64_t)x; }
SOFTFP static double ios_floatundidf(uint64_t x) { return (double)x; }

// ---------------- extra Objective-C runtime ----------------
static int ios_class_addMethod(Class_t *c, SEL s, IMP imp, const char *types) {
  if (!c || !s) return 0;
  if (class_lookup(c, s)) { dslogv("class_addMethod %s %s: already present", class_name(c), s); }
  class_add(c, s, (void *)imp); dslog("class_addMethod -[%s %s]", class_name(c), s); return 1;
}
static void *ios_class_getInstanceMethod(Class_t *c, SEL s) {
  // Returns a non-NULL token when the method exists (callers in the game only test it for NULL)
  return c && s && class_lookup(c, s) ? (void *)class_lookup(c, s) : NULL;
}
typedef struct { int32_t *offset; const char *name, *type; uint32_t align, size; } Ivar_t;
static Ivar_t *ios_class_getInstanceVariable(Class_t *c, const char *name) {
  for (; c && name; c = c->superclass) {
    ivar_list_t *l = RO(c)->ivars; if (!l) continue;
    uint32_t es = l->entsize ? l->entsize : sizeof(Ivar_t);
    for (uint32_t i = 0; i < l->count; i++) {
      Ivar_t *v = (Ivar_t *)((uint8_t *)l->v + i * es);
      if (v->name && !strcmp(v->name, name)) return v;
    }
  }
  return NULL;
}
static const uint8_t *ios_class_getIvarLayout(Class_t *c) { return c ? RO(c)->ivarLayout : NULL; }
static const char *ios_ivar_getName(Ivar_t *v) { return v ? v->name : NULL; }
static int32_t ios_ivar_getOffset(Ivar_t *v) { return v && v->offset ? *v->offset : 0; }
static void ios_object_setIvar(id o, Ivar_t *v, id val) { if (o && v && v->offset) *(id *)((uint8_t *)o + *v->offset) = val; }
typedef struct { SEL name; const char *types; } MethodDesc;
static MethodDesc ios_protocol_getMethodDescription(void *proto, SEL s, int req, int inst) { MethodDesc d = {NULL, NULL}; return d; }

// ---------------- CoreFoundation ----------------
static double g_cf_1970 = 978307200.0;   // kCFAbsoluteTimeIntervalSince1970 (data)
static void *g_cf_alloc_default = NULL;         // kCFAllocatorDefault (NULL = default allocator)
static id g_cf_true;                            // kCFBooleanTrue
static int ios_CFNumberGetType(id n) { return 4; }   // kCFNumberSInt64Type: our NSNumber answers longLongValue
static void ios_CFStringAppendCharacters(id s, const uint16_t *ch, int n) {
  char *u = malloc(n * 3 + 1), *q = u;
  for (int i = 0; i < n; i++) { uint32_t c = ch[i];
    if (c < 0x80) *q++ = c; else if (c < 0x800) { *q++ = 0xc0 | c >> 6; *q++ = 0x80 | (c & 63); }
    else { *q++ = 0xe0 | c >> 12; *q++ = 0x80 | ((c >> 6) & 63); *q++ = 0x80 | (c & 63); } }
  *q = 0; id t = nsstring_from_cstr(u); free(u);
  MSG(s, "appendString:", t); objc_release_(t);
}

// ---------------- UIKit drawing context stack ----------------
void cg_push(void *c); void cg_pop(void);
static void ios_UIGraphicsPushContext(void *c) { cg_push(c); }
static void ios_UIGraphicsPopContext(void) { cg_pop(); }

// ---------------- keychain ----------------
// The game stores an installation ID ("uniqueInstallationIdentifier"). It is not kept between launches
// (touchHLE: no effect on the game); SecItemAdd reports success so the game does not retry.
static int ios_SecItemAdd(id attrs, id *result) { if (result) *result = NULL; dslogv("keychain: SecItemAdd (not persisted)"); return 0; }
static int ios_SecItemCopyMatching(id query, id *result) { if (result) *result = NULL; return -25300; }   // errSecItemNotFound
static int ios_SecItemDelete(id query) { return 0; }

static void ios_dyld_stub_binder(void) { dslog("[CPU-bound] [error] dyld_stub_binder called (lazy symbol not bound)"); }

uintptr_t mushi_resolve_symbol(const char *name) {
  static const struct { const char *n; void *p; } t[] = {
    {"__Znwm", ios_new}, {"__ZdlPv", ios_delete}, {"___cxa_atexit", ios_cxa_atexit}, {"___cxa_pure_virtual", ios_cxa_pure_virtual},
    {"__ZSt9terminatev", ios_terminate}, {"___cxa_begin_catch", ios_cxa_begin_catch}, {"__Unwind_SjLj_Resume", ios_unwind_resume},
    {"___gxx_personality_sj0", ios_personality}, {"___objc_personality_v0", ios_personality},
    {"__ZTVN10__cxxabiv117__class_type_infoE", g_typeinfo_vtbl[0]}, {"__ZTVN10__cxxabiv120__si_class_type_infoE", g_typeinfo_vtbl[1]},
    {"_mach_absolute_time", ios_mach_absolute_time}, {"_mach_timebase_info", ios_mach_timebase_info}, {"_host_info", ios_host_info},
    {"___mb_cur_max", &g_mb_cur_max},
    {"_printf", ios_printf}, {"_puts", ios_puts}, {"_vsprintf", ios_vsprintf},
    {"___fixunssfdi", ios_fixunssfdi}, {"___floatundidf", ios_floatundidf},
    {"_class_addMethod", ios_class_addMethod}, {"_class_getInstanceMethod", ios_class_getInstanceMethod},
    {"_class_getInstanceVariable", ios_class_getInstanceVariable}, {"_class_getIvarLayout", ios_class_getIvarLayout},
    {"_ivar_getName", ios_ivar_getName}, {"_ivar_getOffset", ios_ivar_getOffset}, {"_object_setIvar", ios_object_setIvar},
    {"_protocol_getMethodDescription", ios_protocol_getMethodDescription},
    {"_kCFAbsoluteTimeIntervalSince1970", &g_cf_1970}, {"_kCFAllocatorDefault", &g_cf_alloc_default}, {"_kCFBooleanTrue", &g_cf_true},
    {"_CFNumberGetType", ios_CFNumberGetType}, {"_CFStringAppendCharacters", ios_CFStringAppendCharacters},
    {"_UIGraphicsPushContext", ios_UIGraphicsPushContext}, {"_UIGraphicsPopContext", ios_UIGraphicsPopContext},
    {"_SecItemAdd", ios_SecItemAdd}, {"_SecItemCopyMatching", ios_SecItemCopyMatching}, {"_SecItemDelete", ios_SecItemDelete},
    {"dyld_stub_binder", ios_dyld_stub_binder},
  };
  if (!g_cf_true && objc_getClass("NSNumber")) g_cf_true = objc_retain_(MSG((id)objc_getClass("NSNumber"), "numberWithBool:", 1));
  for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++) if (!strcmp(t[i].n, name)) return (uintptr_t)t[i].p;
  return 0;
}

// ---------------- frame time breakdown (measurement) ----------------
// +[GameMain MainLoop] is the game's logic for one frame (called from -[ES1Renderer render]). Its time is added up
// and reported every 5 s together with the time spent presenting (uikit.c).
uint64_t g_t_mainloop;
static IMP g_mainloop_orig;
volatile uint32_t g_mainloop_count;
// The game's own slowdown (build 21; TRASPASO-3 item 7): like Futari's Wait Control, MainLoop estimates the load of
// the frame, stores n at 0x341320 (0x28450) and calls 0x14410(n), which keeps n at 0x3bf918 (its only writer,
// 0x1441c) and sleeps (n - 1) x 16666.67 us (usleep). The port clears 0x3bf918 before MainLoop and reads it after:
// n > 1 = a frame slowed down on purpose, reported apart from the port's own costs (uikit.c).
uint64_t g_t_isleep; uint32_t g_n_islow;
static void bug_guard_report(void), run_note(void);
IMPL static void MainLoop_timed(id self, SEL c) {
  g_mainloop_count++;
  volatile int32_t *wn = (volatile int32_t *)(g_base + 0x3bf918 - g_vmbase);
  *wn = 0;
  uint64_t t0 = sceKernelGetProcessTimeWide();
  ((IMPL void (*)(id, SEL))g_mainloop_orig)(self, c);
  g_t_mainloop += sceKernelGetProcessTimeWide() - t0;
  int32_t n = *wn; if (n > 1 && n < 16) { g_t_isleep += (uint64_t)(n - 1) * 16667; g_n_islow++; }
  bug_guard_report();
  run_note();
}

// ---------------- measurement (build 22): how the game keeps records and unlocks ----------------
// ANALISIS-records-unlock.md. The savedata methods below are wrapped: each distinct call (method, arguments, result)
// is logged once, with the difficulty and rank ivars of savedata and the ship of player 1, so that the next build
// can keep separate records (difficulty x mode x ship) and answer "unlocked" to the menus. Music file ids are logged
// too (they mark stages and bosses). Nothing is changed: every wrapper calls the game's own method.
enum { H_GLS, H_SLS, H_GOS, H_GCS, H_SOS, H_SCS, H_CCN, H_SCCN, H_CLV, H_SCLV, H_GGF, H_SGF, H_DIF, H_RANK, H_GUSP, H_SUSP,
       H_CN, H_SCN, H_N };
static struct { IMP orig; const char *sel; } g_hk[H_N] = {
  {0, "getLocalScore:"}, {0, "setLocalScore:record:"}, {0, "getOpenedStage:stageNo:"}, {0, "getClearStage:stageNo:"},
  {0, "setOpenedStage:stageNo:state:"}, {0, "setClearStage:stageNo:clear:"}, {0, "continueCanNum"}, {0, "setContinueCanNum:"},
  {0, "creditLV"}, {0, "setCreditLV:"}, {0, "getGuideFlag:"}, {0, "setGuideFlag:state:"}, {0, "diffic"}, {0, "rank"},
  {0, "getUseShotPower:"}, {0, "setUseShotPower:use:"}, {0, "continueNum"}, {0, "setContinueNum:"}};
static volatile uint8_t *g_sd;   // the savedata object (captured by the wrappers)
static int sd_i(int off) { return g_sd ? *(volatile int32_t *)(g_sd + off) : -99; }
static uint32_t g_mlog_keys[1024]; static int g_mlog_n;
static void mlog(int h, int a, int b, int c, int r, const char *extra) {
  uint32_t k = (uint32_t)h * 2654435761u ^ (uint32_t)a * 40503u ^ (uint32_t)b * 977u ^ (uint32_t)c * 131u ^ (uint32_t)r * 7919u;
  for (int i = 0; i < g_mlog_n; i++) if (g_mlog_keys[i] == k) return;
  if (g_mlog_n >= 1024) return;
  g_mlog_keys[g_mlog_n++] = k;
  char pad_ship(void); extern int pad_run_active(void);
  dslogv("savedata: %s (%d, %d, %d) -> %d%s [diffic %d, rank %d, ship %c, %s]", g_hk[h].sel, a, b, c, r, extra ? extra : "",
        sd_i(0x304), sd_i(0x3f8), pad_ship(), pad_run_active() ? "run" : "menus");
}
#define ORIG(h, T) ((IMPL T)g_hk[h].orig)
#define W0(fn, h) IMPL static int fn(id s, SEL c) { g_sd = (uint8_t *)s; int r = ORIG(h, int (*)(id, SEL))(s, c); mlog(h, 0, 0, 0, r, 0); return r; }
#define W1(fn, h) IMPL static int fn(id s, SEL c, int a) { g_sd = (uint8_t *)s; int r = ORIG(h, int (*)(id, SEL, int))(s, c, a); mlog(h, a, 0, 0, r, 0); return r; }
#define W2(fn, h) IMPL static int fn(id s, SEL c, int a, int b) { g_sd = (uint8_t *)s; int r = ORIG(h, int (*)(id, SEL, int, int))(s, c, a, b); mlog(h, a, b, 0, (signed char)r, 0); return r; }
#define S1(fn, h) IMPL static void fn(id s, SEL c, int a) { g_sd = (uint8_t *)s; mlog(h, a, 0, 0, 0, " (set)"); ORIG(h, void (*)(id, SEL, int))(s, c, a); }
#define S2(fn, h) IMPL static void fn(id s, SEL c, int a, int b) { g_sd = (uint8_t *)s; mlog(h, a, b, 0, 0, " (set)"); ORIG(h, void (*)(id, SEL, int, int))(s, c, a, b); }
#define S3(fn, h) IMPL static void fn(id s, SEL c, int a, int b, int d) { g_sd = (uint8_t *)s; mlog(h, a, b, d, 0, " (set)"); ORIG(h, void (*)(id, SEL, int, int, int))(s, c, a, b, d); }
W2(w_gos0, H_GOS) W2(w_gcs0, H_GCS) S3(w_sos, H_SOS) S3(w_scs, H_SCS) W0(w_ccn0, H_CCN) S1(w_sccn, H_SCCN) W0(w_clv0, H_CLV)
S1(w_sclv, H_SCLV) W1(w_ggf0, H_GGF) S2(w_sgf, H_SGF) W0(w_dif, H_DIF) W0(w_rank, H_RANK) W1(w_gusp, H_GUSP) S2(w_susp, H_SUSP)
W0(w_cn, H_CN) S1(w_scn, H_SCN)
// ---------------- Unlock All (overlay option, build 24; TRASPASO-3 item 9) ----------------
// With UNLOCK ALL ON (options.txt unlock_all=on, read at start: a restart applies it), the menus are told that every
// stage of every mode is open and cleared, that Maniac and Ultra are unlocked (guide flags 7 / 8 = 2: the build 22
// log shows 2 = unlocked and its notice seen, as in Futari) and that the credits are at their highest level (creditLV
// 10, 10 continues: the table at 0xfd874 goes up to 10). The game's save is never changed; OFF gives the real progress
// back. During a run the real values are given (stage clear, end of game, credit level), so what is really earned
// while ON is still saved. Credits (continueCanNum) are 10 during the run too.
static int unlock_on(void) { extern int ov_unlock_all(void); return ov_unlock_all(); }
static void unlock_note(int k, const char *what) { static int said[5]; if (said[k]) return; said[k] = 1; dslog("unlock all: the game asked %s - answered as unlocked", what); }
IMPL static int w_gos(id s, SEL c, int m, int st) {
  extern int pad_run_active(void); int r = w_gos0(s, c, m, st);
  if (unlock_on() && !pad_run_active() && m >= 0 && m <= 2 && st >= 0 && st <= 4) { unlock_note(0, "for an opened stage"); return 1; }
  return r;
}
IMPL static int w_gcs(id s, SEL c, int m, int st) {
  extern int pad_run_active(void); int r = w_gcs0(s, c, m, st);
  if (unlock_on() && !pad_run_active() && m >= 0 && m <= 2 && st >= 0 && st <= 4) { unlock_note(1, "for a cleared stage"); return 1; }
  return r;
}
IMPL static int w_ggf(id s, SEL c, int k) {
  extern int pad_run_active(void); int r = w_ggf0(s, c, k);
  if (unlock_on() && !pad_run_active() && (k == 7 || k == 8)) { unlock_note(2, k == 7 ? "whether Maniac is unlocked" : "whether Ultra is unlocked"); return 2; }
  return r;
}
IMPL static int w_ccn(id s, SEL c) { int r = w_ccn0(s, c); if (unlock_on()) { unlock_note(3, "for the number of credits (10)"); return 10; } return r; }
IMPL static int w_clv(id s, SEL c) {
  extern int pad_run_active(void); int r = w_clv0(s, c);
  if (unlock_on() && !pad_run_active()) { unlock_note(4, "for the credit level (10)"); return 10; }
  return r;
}
IMPL static uint32_t *w_gls(id s, SEL c, int slot) {
  g_sd = (uint8_t *)s;
  uint32_t *r = ORIG(H_GLS, uint32_t *(*)(id, SEL, int))(s, c, slot);
  char x[48]; snprintf(x, sizeof x, " (score %llu)", r ? (unsigned long long)r[0] | (unsigned long long)r[1] << 32 : 0ull);
  mlog(H_GLS, slot, 0, 0, r ? (int)r[0] : -1, x);
  return r;
}
IMPL static int w_sls(id s, SEL c, int slot, uint32_t *rec) {
  g_sd = (uint8_t *)s;
  char pad_ship(void);
  if (rec) dslogv("savedata: setLocalScore:record: slot %d (mode %d, %s) score %llu | +08 %d +0c %d +10 %d +14 %d +18 %d [diffic %d, rank %d, ship %c]",
                 slot, (slot - 1) / 6, (slot - 1) % 6 == 5 ? "all stages" : "one stage", (unsigned long long)rec[0] | (unsigned long long)rec[1] << 32,
                 (int)rec[2], (int)rec[3], (int)rec[4], (int)rec[5], (int)rec[6], sd_i(0x304), sd_i(0x3f8), pad_ship());
  int r = ORIG(H_SLS, int (*)(id, SEL, int, uint32_t *))(s, c, slot, rec);
  dslogv("savedata: setLocalScore:record: -> %d (0 = stored as the game's record)", r);
  return r;
}
static IMP g_bgm_init_orig;
static void rec_music(int file);
IMPL static id bgm_init(id self, SEL c, int file, int mode) {
  static int n; if (n++ < 400) dslogv("music: file id %d (mode %d)", file, mode);
  rec_music(file);
  id r = ((IMPL id (*)(id, SEL, int, int))g_bgm_init_orig)(self, c, file, mode);
  { void music_player_new(void *, int); music_player_new(r, file); }   // Stage Music (1.1)
  return r;
}
static void records_measure_hooks(void) {
  void *const w[H_N] = {(void *)w_gls, (void *)w_sls, (void *)w_gos, (void *)w_gcs, (void *)w_sos, (void *)w_scs, (void *)w_ccn,
                        (void *)w_sccn, (void *)w_clv, (void *)w_sclv, (void *)w_ggf, (void *)w_sgf, (void *)w_dif, (void *)w_rank,
                        (void *)w_gusp, (void *)w_susp, (void *)w_cn, (void *)w_scn};
  Class_t *sd = objc_getClass("savedata"); int n = 0;
  if (sd) for (int h = 0; h < H_N; h++) {
    if (h == H_GLS || h == H_SLS) continue;   // build 23: the records hooks (below) take these two
    g_hk[h].orig = class_lookup(sd, sel_registerName(g_hk[h].sel));
    if (g_hk[h].orig) { class_add(sd, g_hk[h].sel, w[h]); n++; } else dslog("[warning] measurement: savedata %s not found", g_hk[h].sel);
  }
  Class_t *b = objc_getClass("evacBgmPlayer");
  if (b && (g_bgm_init_orig = class_lookup(b, sel_registerName("initWithFileID:mode:")))) class_add(b, "initWithFileID:mode:", bgm_init);
  dslogv("measurement: %d savedata methods and the music file ids logged (records and unlocks, build 22)", n);
  { extern int ov_unlock_all(void); dslog("unlock all: %s (the game's save is never changed)", ov_unlock_all() ? "ON" : "OFF"); }
  void records_hooks(void); records_hooks();
}
static void run_note(void) {   // start and end of each run, from MainLoop
  extern int pad_run_active(void); char pad_ship(void);
  static int was; int r = pad_run_active();
  if (r == was) return;
  was = r;
  { void rec_run_start(int started); rec_run_start(r); }
  dslogv("run: %s [diffic %d, rank %d, continueNum %d, continueCanNum %d, creditLV %d, ship %c, layout %d]", r ? "started" : "ended",
        sd_i(0x304), sd_i(0x3f8), sd_i(0x2e0), sd_i(0x2e4), sd_i(0x2ec), pad_ship(), *(volatile uint8_t *)(g_base + 0x471970 - g_vmbase));
}

// ---------------- records per difficulty, mode, shot type and course (build 23) ----------------
// ANALISIS-records-unlock.md, TRASPASO-3 item 8. The game keeps one record per slot (slot = 6 x mode + k + 1, k = 0-4
// Score Attack stage, 5 All Stages) inside savedata; it reads them with -[savedata getLocalScore:] (Course Select and
// the comparison before saving) and writes them with setLocalScore:record: only when the score is above what
// getLocalScore: gave. The port answers both from its own table, indexed also by difficulty and shot type, so the
// game's own screen and its comparison use the record of the chosen combination. ux0:data/mushihimesama/records.dat
// (empty at first; deleting it deletes only these records). The game's own table is still written by the game.
#define REC_FILE GAME_DIR "/records.dat"
#define NDIFF 4
#define NSLOT 19
#define NTYPE 3
typedef struct { uint32_t w[9]; } Rec;   // words 0-1 score, 2 stage index (game), 3-6 as the game gives them, 7-8 date
static struct { char magic[4]; uint32_t version; Rec r[NDIFF][NSLOT][NTYPE]; uint8_t info[NDIFF][NSLOT][NTYPE]; } g_recs;
static id g_rsd;   // the game's savedata object
static IMP g_gls_orig, g_sls_orig, g_date_orig[6];
static int g_recs_ok, g_hs_mode = -1;
#define GW(a) (*(volatile uint32_t *)(g_base + (a) - g_vmbase))
// savedata.diffic (+0x304) keeps the difficulty minus one: Novice -1, Normal 0, Hard 1, Hell 2 (build 22 log).
static int rec_diff(id sd) { int d = *(volatile int32_t *)((uintptr_t)sd + 0x304) + 1; return d >= 0 && d < NDIFF ? d : -1; }
// Shot type chosen in the menu (order of the menu: M = 0, W = 1, S = 2): the int at 0x3b2fc8. The menu writes it
// through the pointer slot 0x118a08 (game+0xdad90 / 0xdadc6 / 0xdadfc), the player code reads it at the start of a
// game (game+0x41c90, 0x41e1c: getUseShotPower: with it; build 22: the S run asked type 2 first, the W run type 1).
// Build 23 read the int behind the slot 0x118188 instead (another value, always 0: every record went to M-Power).
// The type of a run is the one chosen at its start (user's decision: the shot item does not change it).
static int menu_type(void) {
  int v = *(volatile int32_t *)(g_base + 0x3b2fc8 - g_vmbase); return v >= 0 && v < NTYPE ? v : -1;
}
static int g_run_type = -1, g_in_run;
void rec_run_start(int started) {
  char pad_ship(void);
  g_in_run = started;
  if (started) { g_run_type = menu_type(); extern void rec_credits_reset(void); rec_credits_reset(); }
  void rec_track_reset(void); if (started) rec_track_reset();
  dslogv("records: run %s - shot type from the menu %d (%s)%s", started ? "started" : "ended", menu_type(),
        menu_type() == 0 ? "M" : menu_type() == 1 ? "W" : menu_type() == 2 ? "S" : "?", started ? "" : "");
}
static int rec_type(void) { return g_in_run && g_run_type >= 0 ? g_run_type : menu_type(); }
static const char *const g_dname[NDIFF] = {"Novice", "Normal", "Hard", "Hell"};
static const char *const g_tname[NTYPE] = {"M-Power", "W-Power", "S-Power"};
static void slot_name(int s, char *b, int n) {
  static const char *const m[3] = {"Original", "Maniac", "Ultra"};
  if (s < 1 || s > 18) { snprintf(b, n, "slot %d", s); return; }
  int mo = (s - 1) / 6, k = (s - 1) % 6;
  if (k == 5) snprintf(b, n, "%s All Stages", m[mo]); else snprintf(b, n, "%s Score Attack stage %d", m[mo], k + 1);
}
static void recs_save(void) {
  SceUID fd = sceIoOpen(REC_FILE ".tmp", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  int w = fd >= 0 ? sceIoWrite(fd, &g_recs, sizeof g_recs) : fd; if (fd >= 0) sceIoClose(fd);
  if (w != (int)sizeof g_recs) { dslog("[error] records: %s not written (%#x)", REC_FILE, w); return; }
  sceIoRemove(REC_FILE); sceIoRename(REC_FILE ".tmp", REC_FILE);
}
static void recs_load(void) {
  memset(&g_recs, 0, sizeof g_recs);
  SceUID fd = sceIoOpen(REC_FILE, SCE_O_RDONLY, 0);
  int r = fd >= 0 ? sceIoRead(fd, &g_recs, sizeof g_recs) : fd; if (fd >= 0) sceIoClose(fd);
  if (memcmp(g_recs.magic, "MREC", 4) || (g_recs.version != 1 && g_recs.version != 2) || r != (int)sizeof g_recs) {
    memset(&g_recs, 0, sizeof g_recs); memcpy(g_recs.magic, "MREC", 4); g_recs.version = 2;
    dslog("records: %s %s - starting with no records", REC_FILE, fd < 0 ? "not found" : "not valid");
  } else {
    int n = 0; for (int d = 0; d < NDIFF; d++) for (int s = 0; s < NSLOT; s++) for (int t = 0; t < NTYPE; t++) if (g_recs.r[d][s][t].w[0] | g_recs.r[d][s][t].w[1]) n++;
    dslog("records: %s loaded, %d records", REC_FILE, n);
    // 1.12: only the first credit counts. Word 6 of the game's record is the continues of that run (score object +0x28,
    // +1 per continue, at most 9: game+0x42e50 / 0x42e80). Version 1 files (1.01-1.11) may hold records made with
    // continues: they are removed once, and the file becomes version 2.
    if (g_recs.version == 1) {
      static const char *const mn[3] = {"Original", "Maniac", "Ultra"}; static const char *const tn[3] = {"M", "W", "S"};
      static const char *const dn[4] = {"Novice", "Normal", "Hard", "Hell"};
      int del = 0;
      for (int d = 0; d < NDIFF; d++) for (int s = 1; s <= 18; s++) for (int t = 0; t < NTYPE; t++) {
        Rec *q = &g_recs.r[d][s][t];
        if (!(q->w[0] | q->w[1]) || !q->w[6]) continue;
        int k = (s - 1) % 6;
        dslog("records: removed (made with %u continues): %s, %s %s%s%s, %s-Power: %llu", (unsigned)q->w[6], dn[d], mn[(s - 1) / 6],
              k == 5 ? "All Stages" : "Score Attack stage ", k == 5 ? "" : (const char *[]){"1", "2", "3", "4", "5"}[k], "", tn[t],
              (unsigned long long)((uint64_t)q->w[0] | ((uint64_t)q->w[1] << 32)));
        memset(q, 0, sizeof *q); g_recs.info[d][s][t] = 0; del++;
      }
      g_recs.version = 2; recs_save();
      dslog("records: update to 1.12 - %d record%s made with continues removed (only the first credit counts)", del, del == 1 ? "" : "s");
    }
  }
}
static Rec *rec_for(id sd, int slot, int *pd, int *pt) {
  g_rsd = sd;
  int d = rec_diff(sd), t = rec_type(); if (pd) *pd = d; if (pt) *pt = t;
  if (slot < 1 || slot >= NSLOT || d < 0 || t < 0) return NULL;
  return &g_recs.r[d][slot][t];
}
// ---- where the game ended, from the music (build 22 log): file id 1-5 = stage 1-5, 0 = boss, 8 = stage 5 boss
// (its own music), 9 = True Last Boss last form, 10 = stage cleared, 7 = Game Over / Continue, 6 = ending, 11 = menus.
// Labels (arcade ranking notation, user): Stage n, Sn Boss, S5 Boss1 (the stage 5 boss), S5 Boss2 (the True Last
// Boss, Ultra with one credit: boss music 0 after the stage 5 boss, then 9), ALL (stage 5 cleared).
// info: 1-5 Stage n, 11-14 Sn Boss, 15 S5 Boss1, 21 S5 Boss2, 30 ALL.
static int g_trk_stage, g_trk_boss, g_trk_s5boss, g_trk_tlb, g_trk_clear;
static int lives_set(int infinite, int flush);
static void test_lives_point(int point) {   // point 0 = run start, 2 = stage 5 boss, 3 = True Last Boss
  extern int ov_test_lives(void); int m = ov_test_lives();
  if (m < 2) return;
  if (point == 0) { lives_set(1, 1); return; }
  if (point == m && lives_set(0, 1))
    dslog("test: infinite lives OFF from now on (%s appeared): a Game Over here can be tested", point == 2 ? "the stage 5 boss" : "the True Last Boss");
}
void rec_track_reset(void) { g_trk_stage = g_trk_boss = g_trk_s5boss = g_trk_tlb = g_trk_clear = 0; test_lives_point(0); }
static void rec_music(int f) {
  if (f >= 1 && f <= 5) { g_trk_stage = f; g_trk_boss = g_trk_s5boss = g_trk_tlb = g_trk_clear = 0; }
  else if (f == 8 && g_trk_stage == 5) { g_trk_s5boss = 1; test_lives_point(2); }
  else if ((f == 0 || f == 9) && g_trk_stage == 5 && g_trk_s5boss) { if (!g_trk_tlb) test_lives_point(3); g_trk_tlb = 1; }
  else if (f == 0) g_trk_boss = 1;
  else if (f == 10) g_trk_clear = 1;
}
static int end_info(int rec_stage) {
  int info;
  if (g_trk_stage == 5 && g_trk_clear) info = 30;
  else if (g_trk_stage == 5 && g_trk_tlb) info = 21;
  else if (g_trk_stage == 5 && (g_trk_s5boss || g_trk_boss)) info = 15;
  else if (g_trk_stage >= 1 && g_trk_stage <= 4 && (g_trk_boss || g_trk_clear)) info = 10 + g_trk_stage;
  else if (g_trk_stage >= 1 && g_trk_stage <= 5) info = g_trk_stage;
  else info = rec_stage >= 0 && rec_stage <= 4 ? rec_stage + 1 : 0;
  dslog("records: end of game - stage %d (record says index %d), boss %d, stage 5 boss %d, True Last Boss %d, cleared %d -> %d",
        g_trk_stage, rec_stage, g_trk_boss, g_trk_s5boss, g_trk_tlb, g_trk_clear, info);
  return info;
}
static void info_name(int info, int rec_stage, char *b, int n) {
  if (info >= 1 && info <= 5) snprintf(b, n, "Stage %d", info);
  else if (info >= 11 && info <= 14) snprintf(b, n, "S%d Boss", info - 10);
  else if (info == 15) snprintf(b, n, "S5 Boss1");
  else if (info == 21) snprintf(b, n, "S5 Boss2");
  else if (info == 30) snprintf(b, n, "ALL");
  else if (rec_stage >= 0 && rec_stage <= 4) snprintf(b, n, "Stage %d", rec_stage + 1);
  else snprintf(b, n, "-");
}
// for the Highscores screen (next build): All Stages record of difficulty d, mode m (0-2), shot type t
int hs_get(int d, int m, int t, uint64_t *score, char *stage, int sn, int *info, double *date) {
  if (d < 0 || d >= NDIFF || m < 0 || m > 2 || t < 0 || t >= NTYPE || !g_recs_ok) return 0;
  int slot = 6 + 6 * m; Rec *r = &g_recs.r[d][slot][t];
  uint64_t sc = (uint64_t)r->w[0] | ((uint64_t)r->w[1] << 32);
  if (!sc) return 0;
  *score = sc; info_name(g_recs.info[d][slot][t], (int)r->w[2], stage, sn); memcpy(date, &r->w[7], 8);
  *info = g_recs.info[d][slot][t];
  if (!*info && r->w[2] <= 4) *info = (int)r->w[2] + 1;   // (no music seen: the stage number of the game's record)
  return 1;
}
// page to open on: the difficulty and mode last chosen in the game (Novice / Original if none yet)
void hs_page(int *d, int *m) {
  int dd = g_rsd ? rec_diff(g_rsd) : -1; *d = dd >= 0 ? dd : 0;
  int mm = g_hs_mode; *m = mm >= 0 && mm <= 2 ? mm : 0;
  dslog("highscores: opened on difficulty %d, mode %d", *d, *m);
}
// reset: one difficulty (0-3) or all (-1); All Stages and Score Attack records
void hs_reset(int d) {
  for (int k = 0; k < NDIFF; k++) if (d < 0 || d == k) { memset(g_recs.r[k], 0, sizeof g_recs.r[k]); memset(g_recs.info[k], 0, sizeof g_recs.info[k]); }
  recs_save();
  dslog("highscores: reset %s%s", d < 0 ? "all difficulties" : "difficulty ", d < 0 ? "" : g_dname[d]);
}
// seconds since 2001-01-01 UTC (as the game stores dates) -> local date and time of the Vita, as the PC replay list
void hs_fmt_date(double d, char *b, int n) {
  SceDateTime dt; SceRtcTick u, l;
  sceRtcSetTime_t(&dt, (time_t)(d + 978307200.0)); sceRtcGetTick(&dt, &u);
  if (sceRtcConvertUtcToLocalTime(&u, &l) >= 0) sceRtcSetTick(&dt, &l);
  snprintf(b, n, "%04d/%02d/%02d %02d:%02d", dt.year, dt.month, dt.day, dt.hour, dt.minute);
}
static uint64_t rec_score(const uint32_t *w) { return (uint64_t)w[0] | ((uint64_t)w[1] << 32); }
IMPL static void *gls_w(id self, SEL c, int slot) {
  int d, t; Rec *r = rec_for(self, slot, &d, &t);
  if (!r) {   // no valid difficulty / shot type yet (start of the game): the game's own record
    static int warned; if (warned++ < 5) dslog("records: read of slot %d with difficulty %d, shot type %d -> game's own table", slot, d, t);
    return ((IMPL void *(*)(id, SEL, int))g_gls_orig)(self, c, slot);
  }
  static int ls = -1, ld = -1, lt = -1; static uint64_t lsc = ~0ULL; static int nlog;
  if ((slot != ls || d != ld || t != lt || rec_score(r->w) != lsc) && nlog < 400) {
    char sn[48]; slot_name(slot, sn, sizeof sn); nlog++;
    dslogv("records: shown %s, %s, %s: %llu", g_dname[d], sn, g_tname[t], (unsigned long long)rec_score(r->w));
  }
  ls = slot; ld = d; lt = t; lsc = rec_score(r->w);
  { static uint64_t lt_us; uint64_t now = sceKernelGetProcessTimeWide();   // a lone read (Course Select), not the bulk reads
    if (now - lt_us > 100000 && slot >= 1 && slot <= 18) g_hs_mode = (slot - 1) / 6; lt_us = now; }
  return r->w;
}
IMPL static int sls_w(id self, SEL c, int slot, uint32_t *rec) {
  int d, t; Rec *r = rec_for(self, slot, &d, &t);
  int res = ((IMPL int (*)(id, SEL, int, uint32_t *))g_sls_orig)(self, c, slot, rec);   // the game's own table too
  if (!r || !rec) { dslog("[warning] records: record of slot %d not kept (difficulty %d, shot type %d)", slot, d, t); return res; }
  char sn[48]; slot_name(slot, sn, sizeof sn);
  // 1.12 (user, as Black Label): a record is the first credit only (ALL = 1CC). The game offers it right after that
  // credit's last life (game+0x4289e, same call chain as death_c); later credits and an ALL after a continue are not kept.
  { extern int rec_after_continue(void);
    if (rec_after_continue()) { dslog("records: %s, %s, %s: %llu after a continue, not saved (only the first credit counts)",
                                      g_dname[d], sn, g_tname[t], (unsigned long long)rec_score(rec)); return res; } }
  uint64_t ns = rec_score(rec), os = rec_score(r->w);
  if (ns <= os) { dslog("records: %s, %s, %s: %llu is not above %llu, not saved", g_dname[d], sn, g_tname[t], (unsigned long long)ns, (unsigned long long)os); return res; }
  int info = end_info((int)rec[2]);
  for (int k = 0; k < 7; k++) r->w[k] = rec[k];
  double now = (double)time(NULL) - 978307200.0;   // NSDate reference date (2001-01-01), as the game stores it
  memcpy(&r->w[7], &now, 8);
  g_recs.info[d][slot][t] = (uint8_t)info;
  recs_save();
  char en[24]; info_name(info, (int)rec[2], en, sizeof en);
  char pad_ship(void);
  dslog("records: NEW RECORD %s, %s, %s: %llu (before %llu), %s, saved in %s (player now %c)", g_dname[d], sn, g_tname[t],
        (unsigned long long)ns, (unsigned long long)os, en, REC_FILE, pad_ship());
  return res;
}
// -[savedata getLocalYear: ... getLocalSecond:]: the game's own code turns the date of the slot (+0x1c, double) into the
// value; our record's date is put into the game's slot for the call and then restored.
#define DATE_W(i) IMPL static int date_w##i(id self, SEL c, int slot) { \
    uint32_t *g = ((IMPL uint32_t *(*)(id, SEL, int))g_gls_orig)(self, sel_registerName("getLocalScore:"), slot); \
    Rec *r = rec_for(self, slot, NULL, NULL); \
    if (!g || !r) return ((IMPL int (*)(id, SEL, int))g_date_orig[i])(self, c, slot); \
    uint32_t keep[2] = {g[7], g[8]}; g[7] = r->w[7]; g[8] = r->w[8]; \
    int v = ((IMPL int (*)(id, SEL, int))g_date_orig[i])(self, c, slot); \
    g[7] = keep[0]; g[8] = keep[1]; return v; }
DATE_W(0) DATE_W(1) DATE_W(2) DATE_W(3) DATE_W(4) DATE_W(5)
void records_hooks(void) {
  static const char *const dsel[6] = {"getLocalYear:", "getLocalMonth:", "getLocalDay:", "getLocalHour:", "getLocalMin:", "getLocalSecond:"};
  void *const dw[6] = {(void *)date_w0, (void *)date_w1, (void *)date_w2, (void *)date_w3, (void *)date_w4, (void *)date_w5};
  Class_t *sd = objc_getClass("savedata");
  int ok = 0;
  if (sd) {
    g_gls_orig = class_lookup(sd, sel_registerName("getLocalScore:"));
    g_sls_orig = class_lookup(sd, sel_registerName("setLocalScore:record:"));
    ok = g_gls_orig && g_sls_orig;
    for (int i = 0; i < 6; i++) g_date_orig[i] = class_lookup(sd, sel_registerName(dsel[i]));
  }
  if (!ok) { dslog("[warning] records: savedata methods NOT FOUND - the game's own records are used"); return; }
  recs_load();
  class_add(sd, "getLocalScore:", gls_w); class_add(sd, "setLocalScore:record:", sls_w);
  for (int i = 0; i < 6; i++) if (g_date_orig[i]) class_add(sd, dsel[i], dw[i]); else dslog("[warning] records: savedata %s not found", dsel[i]);
  g_recs_ok = 1;
  dslog("records: separated by difficulty, mode, shot type and course (%s)", REC_FILE);
}

// ---------------- sleep / resume (build 25) ----------------
// A Reddit user's Vita freezes both games when it wakes up (log ends without an error); the user's own Fat resumes
// fine. The log now says when the Vita goes to sleep and wakes up, so a freeze after waking can be located (the
// watchdog lines follow), and the CPU clock of the run is set again after waking (the Vita restores its default).
#include <psp2/power.h>
static int power_cb(int id, int count, int notify, void *common) {
  static int asleep;   // the system and the app notices both arrive: one line per sleep and per wake (build 25 logged two)
  if ((notify & (SCE_POWER_CB_SYSTEM_SUSPEND | SCE_POWER_CB_APP_SUSPEND)) && !asleep) { asleep = 1; dslog("power: the Vita is going to sleep"); dslog_flush(); }
  if (notify & (SCE_POWER_CB_SYSTEM_RESUME | SCE_POWER_CB_APP_RESUME)) {
    if (asleep) { asleep = 0; dslog("power: the Vita woke up (CPU %d MHz)", scePowerGetArmClockFrequency()); }
    void gfx_clock_reapply(void); gfx_clock_reapply(); }   // (on every resume, logged or not)
  return 0;
}
static int power_thread(SceSize n, void *p) {
  SceUID cb = sceKernelCreateCallback("mh_power_cb", 0, power_cb, NULL);
  int r = cb >= 0 ? scePowerRegisterCallback(cb) : cb;
  dslog("power: sleep / resume callback %s (%#x)", r >= 0 ? "registered" : "NOT registered", r);
  for (;;) sceKernelDelayThreadCB(1000000);
  return 0;
}
void power_watch_start(void) {
  SceUID t = sceKernelCreateThread("mh_power", power_thread, 0x10000100 - 0x20, 0x4000, 0, 0, NULL);
  if (t >= 0) sceKernelStartThread(t, 0, NULL);
}
// ---------------- fix for a bug of the game itself: stage 2 boss legs (build 21) ----------------
// The stage 2 boss (6 destructible legs) fires from one of its legs: update 0x79ac8 (set up by 0x79a60) keeps the
// leg index in work+0x24 and the offsets of the 6 legs are at 0x10b010 (8 bytes each). The game loads the index into
// lr at 0x79b1e and, when it picks a new leg (0x79b2e-0x79b5c), stores the new index but still uses the OLD one in lr.
// The work block comes from the game's pool (0x39e2c, 64-byte blocks that are not cleared), so on the first shot the
// old index is whatever another enemy left there: 0x780000 in two logs (user and Reddit, 1.0, Ultra), a read 60 MB
// past the table -> data abort at 0x79b6c. On the iPhone that read probably lands in mapped memory (one burst from a
// wrong point). The guard: "ldr.w pc, [pc, #4]" at 0x79b5e jumps to b2_thunk, which keeps the game's index when it is
// 0-5 and otherwise uses the leg just chosen (work+0x24), or 0; then it does the two original loads and returns to
// 0x79b70.
uint32_t g_b2_table, g_b2_ret; volatile uint32_t g_b2_count, g_b2_bad, g_b2_new;
// TEST BUILDS: B2_FORCE_TEST (1 in build 22, guard verified there) replaces the game's index with the bad value of the crash logs (0x780000) on every
// 32nd call, so the guard is seen working on hardware. Not in a release.
#define B2_FORCE_TEST 0
volatile uint32_t g_b2_calls, g_b2_force = B2_FORCE_TEST;
__asm__(".arm\n .align 2\n .global b2_thunk\n b2_thunk:\n"
  "  ldr r0, =g_b2_calls\n  ldr r1, [r0]\n  add r1, r1, #1\n  str r1, [r0]\n"
  "  ldr r0, =g_b2_force\n  ldr r0, [r0]\n  cmp r0, #0\n  beq 2f\n"
  "  tst r1, #31\n  moveq lr, #0x780000\n"
  "2:\n  cmp lr, #5\n  bls 1f\n"
  "  ldr r0, =g_b2_bad\n  str lr, [r0]\n"
  "  ldr lr, [r6, #0x24]\n  cmp lr, #5\n  movhi lr, #0\n"
  "  ldr r0, =g_b2_new\n  str lr, [r0]\n"
  "  ldr r0, =g_b2_count\n  ldr r1, [r0]\n  add r1, r1, #1\n  str r1, [r0]\n"
  "1:\n  ldr r2, =g_b2_table\n  ldr r2, [r2]\n  add r0, r2, lr, lsl #3\n  ldr r1, [r2, lr, lsl #3]\n"
  "  ldr lr, =g_b2_ret\n  ldr pc, [lr]\n"   // (lr is free here: the original code does not read it again)
  ".ltorg\n .thumb\n");
void b2_thunk(void);
// Build 25: the same bug in the Maniac version of the boss (update 0x7924c, table 0x10af80; user: crashes in Maniac
// while the legs break, logs log-crashBoss2 / log-mismoerrorboss2: data abort at 0x792be, index 0x780000 in r5).
// There the old index (r5 = work+0x24, 0x792b2) is read from the table at 0x792be, before the new leg is chosen, and
// the flags of "cmp r0, r3" (0x792b8) are still needed by "bne" at 0x792d0. The Original version (0x78ae4..0x78b36)
// chooses the leg first and then reads the table: that is what the guard does when the index is invalid (first leg
// still alive, as the game's own search). "ldr.w pc, [pc, #4]" at 0x792be jumps to b2m_thunk; it returns to 0x792c8.
// TEST BUILD 25: B2M_FORCE_TEST forces the bad index of the crash logs on every 32nd shot of the Maniac boss. Not in a release.
#define B2M_FORCE_TEST 0
uint32_t g_b2m_table, g_b2m_ret; volatile uint32_t g_b2m_count, g_b2m_bad, g_b2m_new, g_b2m_calls, g_b2m_force = B2M_FORCE_TEST;
__asm__(".arm\n .align 2\n .global b2m_thunk\n b2m_thunk:\n"
  "  mrs r3, apsr\n"                                    // keep the flags of 0x792b8 (r0 / r3 are free here)
  "  ldr r0, =g_b2m_calls\n  ldr r2, [r0]\n  add r2, r2, #1\n  str r2, [r0]\n"
  "  ldr r0, =g_b2m_force\n  ldr r0, [r0]\n  cmp r0, #0\n  beq 4f\n"
  "  tst r2, #31\n  moveq r5, #0x780000\n"
  "4:\n"
  "  cmp r5, #5\n  bls 3f\n"
  "  ldr r0, =g_b2m_bad\n  str r5, [r0]\n"
  "  mov r5, #0\n"
  "1:\n  mov r0, #0x134\n  mul r0, r5, r0\n  ldr r0, [r1, r0]\n  cmp r0, #0\n  bne 2f\n"   // r1 = boss + 0xcc (legs)
  "  add r5, r5, #1\n  cmp r5, #6\n  blo 1b\n  mov r5, #0\n"
  "2:\n  ldr r0, =g_b2m_new\n  str r5, [r0]\n"
  "  ldr r0, =g_b2m_count\n  ldr r2, [r0]\n  add r2, r2, #1\n  str r2, [r0]\n"
  "3:\n  ldr r0, =g_b2m_table\n  ldr r0, [r0]\n  ldr r2, [r0, r5, lsl #3]\n  add r5, r0, r5, lsl #3\n  ldr r5, [r5, #4]\n"
  "  msr APSR_nzcvq, r3\n"
  "  ldr r0, =g_b2m_ret\n  ldr pc, [r0]\n"
  ".ltorg\n .thumb\n");
void b2m_thunk(void);
// On a death the player code calls 0x42fe8 at 0x427f2 ("lives - 1; return lives > 0"); with 0 it goes to Continue /
// Game Over. 1.12: "mov r0, r6; bl 0x42fe8; tst.w r0, #0xff; bne 0x428c2" (0x427f0..0x427fb, r6 = the player's score
// object) jumps to death_thunk, which calls death_c: the same "lives - 1", plus (records, first credit only) the count
// of the credits that ended in this run. Infinite lives (test builds) are a flag here now (they patched 0x427f2 up to
// 1.11). The other caller (0x34986, the lives counted down after the ALL) is not touched.
static volatile int g_inf_lives;
static int g_credits_ended; static uint64_t g_credit_end_us;
uint32_t g_death_ret[2];   // 0x427fc (lives left 0: Continue / Game Over), 0x428c2 (lives left)
int death_c(uint8_t *so) {
  if (g_inf_lives) return 1;
  int32_t l = *(volatile int32_t *)(so + 8) - 1; *(volatile int32_t *)(so + 8) = l;
  if (l > 0) return 1;
  g_credits_ended++; g_credit_end_us = sceKernelGetProcessTimeWide();
  dslog("records: credit %d ended (score %u)%s", g_credits_ended, *(volatile uint32_t *)(so + 0x24),
        g_credits_ended == 1 ? " - the records keep this credit" : " - after a continue: not a record");
  return 0;
}
__asm__(".arm\n .align 2\n .global death_thunk\n death_thunk:\n"
  "  push {r4, lr}\n  mov r4, sp\n  bic sp, sp, #7\n  mov r0, r6\n  bl death_c\n  mov sp, r4\n  pop {r4, lr}\n"
  "  ldr r1, =g_death_ret\n  tst r0, #0xff\n  ldrne r1, [r1, #4]\n  ldreq r1, [r1]\n  bx r1\n"
  ".ltorg\n .thumb\n");
void death_thunk(void);
static int lives_set(int infinite, int flush) { (void)flush; g_inf_lives = infinite; return 1; }
void rec_credits_reset(void) { g_credits_ended = 0; }
int rec_after_continue(void) {
  if (!g_credits_ended) return 0;
  return !(g_credits_ended == 1 && sceKernelGetProcessTimeWide() - g_credit_end_us < 1000000);
}
static void death_patch(void) {
  static const uint8_t orig[12] = {0x30, 0x46, 0x00, 0xf0, 0xf9, 0xfb, 0x10, 0xf0, 0xff, 0x0f, 0x62, 0xd1};
  uint8_t *q = (uint8_t *)(g_base + 0x427f0 - g_vmbase);
  if (memcmp(q, orig, sizeof orig)) { dslog("[warning] records: unexpected code at game+0x427f0, continues are not told apart (records keep the old rule)"); return; }
  g_death_ret[0] = (uint32_t)(g_base + 0x427fc - g_vmbase) | 1; g_death_ret[1] = (uint32_t)(g_base + 0x428c2 - g_vmbase) | 1;
  static const uint8_t jm[8] = {0xdf, 0xf8, 0x04, 0xf0, 0x00, 0xbf, 0x00, 0xbf};   // ldr.w pc, [pc, #4]; nop; nop
  uint32_t t = (uint32_t)(uintptr_t)death_thunk; memcpy(q, jm, 8); memcpy(q + 8, &t, 4);
  dslog("records: only the first credit of a run is kept (game+0x427f0)");
}
void bugfix_patch_code(void) {   // called by pad_patch_code, before the loader flushes the caches
  death_patch();
  static const uint8_t orig[18] = {0x41,0xf2,0xa6,0x42,0xc0,0xf2,0x09,0x02,0x7a,0x44,0x02,0xeb,0xce,0x00,0x52,0xf8,0x3e,0x10};
  uint8_t *p = (uint8_t *)(g_base + 0x79b5e - g_vmbase);
  if (memcmp(p, orig, sizeof orig)) { dslog("[warning] game bug guard: unexpected code at game+0x79b5e, stage 2 boss fix not installed"); return; }
  g_b2_table = (uint32_t)(g_base + 0x10b010 - g_vmbase);
  g_b2_ret = (uint32_t)(g_base + 0x79b70 - g_vmbase) | 1;
  static const uint8_t jmp[6] = {0xdf, 0xf8, 0x04, 0xf0, 0x00, 0xbf};   // ldr.w pc, [pc, #4]; nop
  uint32_t t = (uint32_t)(uintptr_t)b2_thunk;
  memcpy(p, jmp, 6); memcpy(p + 6, &t, 4);
  dslog("game bug guard: stage 2 boss leg index checked (game+0x79b5e)%s",
        g_b2_force ? " - TEST: a bad index is forced on every 32nd shot of that boss" : "");
  { static const uint8_t om[10] = {0x5c,0xf8,0x35,0x20,0x0c,0xeb,0xc5,0x05,0x6d,0x68};
    uint8_t *q = (uint8_t *)(g_base + 0x792be - g_vmbase);
    if (memcmp(q, om, sizeof om)) dslog("[warning] game bug guard: unexpected code at game+0x792be, Maniac stage 2 boss fix not installed");
    else { g_b2m_table = (uint32_t)(g_base + 0x10af80 - g_vmbase); g_b2m_ret = (uint32_t)(g_base + 0x792c8 - g_vmbase) | 1;
      static const uint8_t jm[6] = {0xdf, 0xf8, 0x04, 0xf0, 0x00, 0xbf};   // ldr.w pc, [pc, #4]; nop
      uint32_t tm = (uint32_t)(uintptr_t)b2m_thunk; memcpy(q, jm, 6); memcpy(q + 6, &tm, 4);
      dslog("game bug guard: Maniac stage 2 boss leg index checked (game+0x792be)%s", g_b2m_force ? " - TEST: a bad index is forced on every 32nd shot of that boss" : ""); } }
  // ---- TEST BUILDS: infinite lives (TRASPASO-3 item 10; not in a release) ----
  { extern int ov_test_lives(void); static const char *const nm[4] = {"OFF", "ON", "until the stage 5 boss (boss1)", "until the True Last Boss (boss2)"};
    int m = ov_test_lives();
    if (m && lives_set(1, 0)) dslog("test: infinite lives %s (options.txt test_infinite_lives=off|on|boss1|boss2)", nm[m]);
    else if (!m && TEST_BUILD) dslog("test: infinite lives OFF (options.txt test_infinite_lives)"); }
}
static void bug_guard_report(void) {
  { static uint32_t seenm; uint32_t nm = g_b2m_count;
    if (nm != seenm) { seenm = nm; if (nm <= 50) dslog("[warning] game bug guard: the Maniac stage 2 boss used an invalid leg index %#x (a crash in 1.0 and builds up to 24b); used leg %u instead (%u times so far)",
                                                        (unsigned)g_b2m_bad, (unsigned)g_b2m_new, (unsigned)nm); } }
  static uint32_t seen;
  uint32_t n = g_b2_count;
  if (n == seen) return;
  seen = n;
  if (n <= 50) dslog("[warning] game bug guard: the stage 2 boss used an invalid leg index %#x (a crash in 1.0); used leg %u instead "
                     "(%u times so far)", (unsigned)g_b2_bad, (unsigned)g_b2_new, (unsigned)n);
}
// ---------------- watchdog: main-thread stall diagnosis (Game Over hang) ----------------
// If the main run loop has not completed an iteration for 3 s, the log gets: what the main thread was running
// (breadcrumb set by the run loop), the state of every thread of the port, and then, once each, every wait
// function that is called while stalled, with the thread and the game address that called it.
volatile uint32_t g_loop_iter; const char *volatile g_crumb = "start"; volatile const char *g_crumb_sel = "";
volatile int g_stall;
static SceUID g_wd_uids[24]; static const char *g_wd_names[24]; static int g_wd_n;
void wd_register(SceUID uid, const char *name) { if (g_wd_n < 24) { g_wd_uids[g_wd_n] = uid; g_wd_names[g_wd_n] = name; g_wd_n++; } }
static const char *addr_txt(void *ra, char *b) {
  uintptr_t a = (uintptr_t)ra;
  if (a >= g_base && a < g_base + g_vmsize) sprintf(b, "game+%#x", GAMEADDR(a)); else sprintf(b, "eboot:%p", ra);
  return b;
}
volatile int g_crashed;   // set by on_exception (main.c): after a crash the watchdog stays silent (build 21)
void stall_note(const char *what, void *ra, const char *extra) {
  if (!g_stall || g_crashed) return;
  static struct { const char *w; void *ra; SceUID t; } seen[48]; static int n;
  SceUID t = sceKernelGetThreadId();
  for (int i = 0; i < n; i++) if (seen[i].w == what && seen[i].ra == ra && seen[i].t == t) return;
  if (n >= 48) return;
  seen[n].w = what; seen[n].ra = ra; seen[n].t = t; n++;
  extern int threads_is_main(void);
  char b[32]; SceKernelThreadInfo ti; ti.size = sizeof(ti); const char *nm = "?";
  if (sceKernelGetThreadInfo(t, &ti) >= 0) nm = ti.name;
  dslog("[CPU-bound] stall: %s thread '%s' waiting in %s%s%s, called from %s", threads_is_main() ? "MAIN" : "other", nm, what,
        extra ? " " : "", extra ? extra : "", addr_txt(ra, b));
}
static void wd_threads(const char *when) {
  static const char *st[] = {"?", "running", "ready", "?", "standby", "?", "?", "?", "waiting"};
  for (int i = 0; i < g_wd_n; i++) {
    SceKernelThreadInfo ti; ti.size = sizeof(ti);
    if (sceKernelGetThreadInfo(g_wd_uids[i], &ti) < 0) continue;   // ended
    dslog("  %s thread '%s' (%s): status %s (%u), wait type %#x on %#x, priority %d, core %d, CPU time %llu us",
          when, ti.name, g_wd_names[i], ti.status <= 8 ? st[ti.status] : "dormant/dead", ti.status, ti.waitType, ti.waitId,
          ti.currentPriority, ti.currentCpuId, (unsigned long long)ti.runClocks);
  }
}
static int wd_thread(SceSize n, void *p) {
  uint32_t last = g_loop_iter, lastml = g_mainloop_count; int still = 0, reported = 0;
  for (;;) {
    sceKernelDelayThread(500000);
    if (g_crashed) continue;
    { static int reg; extern int threads_main_uid(void); if (!reg && threads_main_uid()) { reg = 1; wd_register(threads_main_uid(), "main thread"); } }
    uint32_t it = g_loop_iter;
    if (it != last) { last = it; lastml = g_mainloop_count;
      if (reported) { dslog("stall: the main loop is running again"); g_stall = 0; reported = 0; } still = 0; continue; }
    if (++still == 6 && !reported) {   // 3 s
      reported = 1;
      dslog("[CPU-bound] stall: main-thread stall, the main loop has not advanced for 3 s (inside: %s %s; game logic frames %s)",
            g_crumb, g_crumb_sel ? (const char *)g_crumb_sel : "", g_mainloop_count != lastml ? "still advancing" : "stopped");
      wd_threads("at 3 s:");
      g_stall = 1;
    }
    if (still == 16 && reported) { dslog("stall: 8 s (CPU time growing = busy loop, not a wait)"); wd_threads("at 8 s:"); }
  }
  return 0;
}
void watchdog_start(void) {
  SceUID t = sceKernelCreateThread("mh_watchdog", wd_thread, 0x10000100 - 0x20, 0x4000, 0, 0, NULL);
  if (t >= 0) sceKernelStartThread(t, 0, NULL);
}

// ---------------- fix: hang at "Now Loading" after Game Over (build 8) ----------------
// -[evacBgmPlayer dealloc] (0x1bc94) waits with usleep(1000) until its streaming thread isFinished. That thread
// (-streamingBufferThread:, 0x1a858) only ends when cancelFlag (ivar 0x98) is set, and only -stop sets it, and only
// while isPlaying (ivar 0x10) is still true. A track that is not looped (the Game Over tune) clears isPlaying when it
// ends, so a player released after its tune finished waits forever. The flag is set before the original dealloc.
static IMP g_bgm_dealloc_orig;
IMPL static void bgm_dealloc(id self, SEL c) {
  uint8_t *o = (uint8_t *)self;
  { static int k; if (k++ < 40) dslogv("music: player %p released (playing %d, cancel flag %d)", self, o ? o[0x10] : -1, o ? o[0x98] : -1); }
  { void music_player_gone(void *); music_player_gone(self); }   // Stage Music (1.1)
  if (o && !o[0x98]) { o[0x98] = 1; static int n; if (n++ < 3) dslog("music: player released without stop, streaming thread told to end (fix for the Game Over hang)"); }
  ((IMPL void (*)(id, SEL))g_bgm_dealloc_orig)(self, c);
}
void mushi_hooks(void) {
  watchdog_start();
  { void music_init(void); music_init(); }   // Stage Music (1.1): finds the user's MP3s in the background
  power_watch_start();
  { Class_t *b = objc_getClass("evacBgmPlayer");
    if (b) { g_bgm_dealloc_orig = class_lookup(b, sel_registerName("dealloc")); if (g_bgm_dealloc_orig) class_add(b, "dealloc", bgm_dealloc); }
    if (!g_bgm_dealloc_orig) dslog("[warning] evacBgmPlayer dealloc not found: Game Over hang fix not installed"); }
  Class_t *gm = objc_getClass("GameMain");
  if (gm) { g_mainloop_orig = class_lookup(gm->isa, sel_registerName("MainLoop")); if (g_mainloop_orig) class_add_meta(gm, "MainLoop", MainLoop_timed); }
  dslog("measurement: +[GameMain MainLoop] %s", g_mainloop_orig ? "timed" : "NOT FOUND");
  records_measure_hooks();
  // (History diagnostics hooks no longer installed: the History issue was solved in build 13)
}

// ---------------- diagnostics: History text (messageLabelView labels) ----------------
// The History text scrolls over the title. Logs how the game moves and hides its labels, to compare with iOS.
static IMP g_lbl_pos, g_lbl_vis;
IMPL static void Lbl_pos_diag(id self, SEL c, int idx, float x, float y) {
  static int n; if (n++ < 60) dslogv("diag: messageLabelView label %d position (%.1f, %.1f)", idx, x, y);
  ((IMPL void (*)(id, SEL, int, float, float))g_lbl_pos)(self, c, idx, x, y);
}
IMPL static void Lbl_vis_diag(id self, SEL c, int idx, int vis) {
  static int n; if (n++ < 60) dslogv("diag: messageLabelView label %d visible %d", idx, vis);
  ((IMPL void (*)(id, SEL, int, int))g_lbl_vis)(self, c, idx, vis);
}
void mushi_hooks_diag(void) {
  Class_t *k = objc_getClass("messageLabelView"); if (!k) return;
  g_lbl_pos = class_lookup(k, sel_registerName("changePosition:position:"));
  g_lbl_vis = class_lookup(k, sel_registerName("changeVisible:visible:"));
  if (g_lbl_pos) class_add(k, "changePosition:position:", Lbl_pos_diag);
  if (g_lbl_vis) class_add(k, "changeVisible:visible:", Lbl_vis_diag);
}
// vita-elf-create needs room for its SCE data after segment 0 ("segment 1 overlaps", build 22): a small read-only pad
// moves the end of the code away from the start of the data segment.
__attribute__((used)) static const char g_velf_pad[8192] = {1};   // (4096 up to 1.1 test3)
