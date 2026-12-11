#include <stdio.h>
// Bug Princess (Mushihimesama) for PS Vita: loads the iOS executable (game.bin) and runs its main().
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/ctrl.h>
#include <kubridge.h>
#include <string.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include "ds.h"
int convert_game(const char *src, const char *dst, char *err, int errlen);
#include "tstate.h"

int _newlib_heap_size_user = 160 * 1024 * 1024;   // heap for the game (iPhone 4: 512 MB in total; packOnMemory.dat alone is 85 MiB)

static void on_exception(KuKernelExceptionContext *c) {
  { extern volatile int g_crashed; g_crashed = 1; }
  static const char *tipo[] = {"data abort", "prefetch abort", "undefined instruction"};
  int in_game = c->pc >= g_base && c->pc < g_base + g_vmsize;
  SceKernelThreadInfo ti = {sizeof(ti)};
  sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti);
  dslog("[crash] thread '%s' stack %p-%p", ti.name, ti.stack, (char *)ti.stack + ti.stackSize);
  int lr_game = c->lr >= g_base && c->lr < g_base + g_vmsize;
  dslog("[CPU-bound] [crash] %s: pc=%s%#x lr=%s%#x FAR=%08x sp=%08x",
        c->exceptionType < 3 ? tipo[c->exceptionType] : "?", in_game ? "game+" : "eboot:",
        in_game ? GAMEADDR(c->pc) : (unsigned)c->pc, lr_game ? "game+" : "eboot:", lr_game ? GAMEADDR(c->lr) : (unsigned)c->lr,
        (unsigned)c->FAR, (unsigned)c->sp);
  dslog("r0=%08x r1=%08x r2=%08x r3=%08x r4=%08x r5=%08x r6=%08x r7=%08x",
        (unsigned)c->r0, (unsigned)c->r1, (unsigned)c->r2, (unsigned)c->r3, (unsigned)c->r4, (unsigned)c->r5, (unsigned)c->r6, (unsigned)c->r7);
  dslog("eboot: on_exception at %p (to locate pc/lr in the ELF)", (void *)on_exception);
  { char buf[400]; int o = 0; uint32_t *sp = (uint32_t *)c->sp;   // game return addresses on the stack
    for (int i = 0; i < 128 && o < 360; i++) { uint32_t w = sp[i]; if (w >= g_base && w < g_base + g_vmsize && (w & 1)) o += snprintf(buf + o, sizeof(buf) - o, "game+%x ", GAMEADDR(w)); }
    dslog("stack (game return addresses): %s", o ? buf : "(ninguno)"); }
  dslog("Please send a photo of this screen or the file " GAME_DIR "/log.txt. Press START to exit.");
  dslog_flush();
  { int psvDebugScreenShow(void); psvDebugScreenShow(); }   // vitaGL owns the display: show the error text
  for (;;) {
    SceCtrlData pad; sceCtrlPeekBufferPositive(0, &pad, 1);
    if (pad.buttons & SCE_CTRL_START) { dslog_flush(); sceKernelExitProcess(0); }
    sceKernelDelayThread(50000);
  }
}

static int game_thread(SceSize args, void *argp) {
  STACK_PAD();
  uint32_t main_addr = *(uint32_t *)argp;
  static char *argv[] = {GAME_EXE, NULL};
  threads_set_main();
  dslog("calling main() at game+%#x", GAMEADDR(main_addr));
  int r = ((int (*)(int, char **))main_addr)(1, argv);
  dslog("main() returned %d", r);
  return 0;
}

// The data folder was ux0:data/mushihime in test build 1; it is now ux0:data/mushihimesama.
static int migrate_old_folder(void) {
  SceIoStat st;
  if (sceIoGetstat(GAME_DIR, &st) >= 0) return 0;                 // new folder already exists: nothing to do
  if (sceIoGetstat("ux0:data/mushihime", &st) < 0) return 0;      // no old folder
  return sceIoRename("ux0:data/mushihime", GAME_DIR) >= 0 ? 1 : -1;
}
int main(void) {
  int mig = migrate_old_folder();
  dslog_init();
  if (mig == 1) dslog("data folder renamed: ux0:data/mushihime -> " GAME_DIR);
  else if (mig < 0) dslog("[warning] could not rename ux0:data/mushihime to " GAME_DIR "; copy the files by hand");
  dslog(GAME_TITLE " Vita 1.11. Build " __DATE__ " " __TIME__);
  KuKernelExceptionHandlerOpt opt = {sizeof(opt)};
  for (int t = 0; t < 3; t++) kuKernelRegisterExceptionHandler(t, on_exception, NULL, &opt);

  // First launch: build game.bin from the iOS executable copied by the user (convert.c).
  { SceIoStat st; FILE *g = fopen(GAME_DIR "/game.bin", "rb"); char magic[4] = {0};
    if (g) { fread(magic, 1, 4, g); fclose(g); }
    if (memcmp(magic, "DSLD", 4)) {
      dslog("First launch: preparing the game files, please wait...");
      uint64_t t0 = sceKernelGetProcessTimeWide(); char err[256];
      int r = convert_game(GAME_DIR "/app/" GAME_EXE, GAME_DIR "/game.tmp", err, sizeof err);
      if (r == 0) { sceIoRemove(GAME_DIR "/game.bin"); sceIoRename(GAME_DIR "/game.tmp", GAME_DIR "/game.bin");
                    dslog("[OK] game.bin created in %.1f s", (sceKernelGetProcessTimeWide() - t0) / 1e6); }
      else { dslog("[error] %s", err); dslog("Press START to exit."); }
      (void)st;
    } }
  uint32_t main_addr = 0;
  if (load_game(GAME_DIR "/game.bin", &main_addr) == 0) {
    SceUID th = sceKernelCreateThread("mh_main", game_thread, 0x40, 2 * 1024 * 1024, 0, 0x10000 /* core 0 */, NULL);
    sceKernelStartThread(th, sizeof(main_addr), &main_addr);
    sceKernelWaitThreadEnd(th, NULL, NULL);
  }
  dslog("The game has stopped. Press START to exit.");
  { int psvDebugScreenShow(void); psvDebugScreenShow(); }
  for (;;) {
    SceCtrlData pad; sceCtrlPeekBufferPositive(0, &pad, 1);
    if (pad.buttons & SCE_CTRL_START) break;
    sceKernelDelayThread(50000);
  }
  { dslog_flush(); sceKernelExitProcess(0); }
  return 0;
}
