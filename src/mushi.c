// Extra iOS functions and data imported by Bug Princess (not used by Deathsmiles).
// C++ runtime, mach time, stdio, extra Objective-C runtime calls, CoreFoundation constants, keychain.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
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
IMPL static void MainLoop_timed(id self, SEL c) {
  g_mainloop_count++;
  uint64_t t0 = sceKernelGetProcessTimeWide();
  ((IMPL void (*)(id, SEL))g_mainloop_orig)(self, c);
  g_t_mainloop += sceKernelGetProcessTimeWide() - t0;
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
void stall_note(const char *what, void *ra, const char *extra) {
  if (!g_stall) return;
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
  { static int k; if (k++ < 40) dslog("music: player %p released (playing %d, cancel flag %d)", self, o ? o[0x10] : -1, o ? o[0x98] : -1); }
  if (o && !o[0x98]) { o[0x98] = 1; static int n; if (n++ < 3) dslog("music: player released without stop, streaming thread told to end (fix for the Game Over hang)"); }
  ((IMPL void (*)(id, SEL))g_bgm_dealloc_orig)(self, c);
}
void mushi_hooks(void) {
  watchdog_start();
  { Class_t *b = objc_getClass("evacBgmPlayer");
    if (b) { g_bgm_dealloc_orig = class_lookup(b, sel_registerName("dealloc")); if (g_bgm_dealloc_orig) class_add(b, "dealloc", bgm_dealloc); }
    if (!g_bgm_dealloc_orig) dslog("[warning] evacBgmPlayer dealloc not found: Game Over hang fix not installed"); }
  Class_t *gm = objc_getClass("GameMain");
  if (gm) { g_mainloop_orig = class_lookup(gm->isa, sel_registerName("MainLoop")); if (g_mainloop_orig) class_add_meta(gm, "MainLoop", MainLoop_timed); }
  dslog("measurement: +[GameMain MainLoop] %s", g_mainloop_orig ? "timed" : "NOT FOUND");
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
