// Physical controls for Bug Princess (arcade pad bits + arcade movement), injected at the game's own input getters.
//
// Findings (disassembly of 1.0.8):
//  - The touch input module builds an arcade-style pad word per player at 0x20b760 (held) / 0x20b770 (pressed this
//    frame). Getters: 0x15454 (held), 0x15464 (pressed). Bits used by the player: 0x10 = A (Shot; holding it = laser),
//    0x20 = B (Bomb), 0x40 = C (Full Auto), 0x80 = Open/Close touch icon (Switch / Hold Down option control).
//  - Movement: -[player move] (0x3cab0) reads the finger drag of this frame with the getters 0x15434 (dx) and 0x15444
//    (dy), already in arcade 16.16 units, and divides it by a sensitivity (100, 120 or 133, global at slot 0x118070).
//    Before that it updates the arcade speed of Reco at state+0x18 (1/16 px per frame, towards the Shot or Laser
//    speed of the current shot type, with its acceleration), even in touch mode.
// So a held direction is sent as a drag of exactly "current arcade speed" per frame (diagonals x 2896/4096, as the
// arcade's own direction table): Reco moves at the arcade speeds, slows down with the laser, accelerates like the
// arcade, and the touch screen keeps working at the same time.
#include <string.h>
#include <stdio.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/io/fcntl.h>
#include <kubridge.h>
#include "objc.h"

#define G(a) (g_base + (a) - g_vmbase)
#define G32(a) (*(volatile int32_t *)G(a))

// ---- state written by input.c every frame ----
static uint32_t g_frame;               // input frames
static uint32_t g_play_tick = 0x80000000u;   // last frame the movement code ran (= gameplay, not paused)
static uint32_t g_held, g_trig;        // game pad bits from the Vita buttons (gameplay only)
static int g_dirx, g_diry;             // -1, 0, 1
static int32_t g_last_dx, g_last_dy;
static int32_t g_ship_shot_speed;
static int g_rapid_held;
static uint8_t *g_oc_obj; static uint16_t g_oc_default; static int g_oc_valid;
int pad_run_active(void);   // Rapid Shot button held (settings in overlay.c)
static int g_autoshot; void pad_set_autoshot(int on);   // drag added this frame (reused by the second reader at 0x3ee78)
int pad_in_play(void) { return g_frame - g_play_tick < 4; }
char pad_ship(void) { return g_ship_shot_speed == 50 ? 'S' : g_ship_shot_speed == 42 ? 'M' : g_ship_shot_speed == 34 ? 'W' : '?'; }
// Game state read from 1.0.8's own globals (see the pause handling in +[GameMain MainLoop] at 0x28324):
//  - pause flag: int behind the pointer slot 0x118028 (0 = running, 1 = paused; written by 0x2a38c / 0x2a3ec)
//  - touch-button layout: byte at 0x471970 (set by 0x29abc). Build 8 log: 2 = title and menus, 4 = a run (stage
//    start, play, deaths, stage results, Game Over / continue); 1 = epilogue (set by 0x35b34, build 9 log): zoomed too, as the user wants
//  - touch buttons enabled: halfword at 0x471974 (cleared while paused)
static int game_paused(void) {
  volatile int32_t *p = (volatile int32_t *)(uintptr_t)*(volatile uint32_t *)G(0x118028);
  return p ? *p : 0;
}
static int game_layout(void) { return *(volatile uint8_t *)G(0x471970); }
int pad_game_paused(void);
static int game_buttons_on(void) { return *(volatile uint16_t *)G(0x471974); }
// A run is in progress (from the first stage to the end of the game, deaths and stage results included) and not paused.
// Zoom (and later the bezel) stays for the whole run: play, pause, deaths, stage results, continue, Game Over and
// epilogue; it goes away only back in the menus (layout 2). (Build 10: pause, continue and Game Over without zoom.)
// Layouts seen: 2 = menus, 4 = run, 1 = epilogue, 0 = Continue / Game Over (build 11 log; 0 is also possible before
// any run, so it only counts after a run started). The run ends when the menus (2) come back.
int pad_run_active(void) {
  static int in_run;
  int l = game_layout();
  if (l == 4 || l == 1) in_run = 1; else if (l == 2) in_run = 0;
  return pad_in_play() || in_run;
}
int pad_can_pause(void) { return pad_in_play() || (game_layout() == 4 && !game_paused()); }
static void log_state_changes(void) {
  static int last = -1; static int n;
  int st = game_layout() | game_paused() << 8 | (game_buttons_on() ? 1 : 0) << 16 | pad_in_play() << 17;
  if (st != last && n < 200) { n++; last = st;
    dslogv("game state: button layout %d, paused %d, buttons %s, player moving %s -> zoom %s", st & 0xff, (st >> 8) & 0xff,
          st & 0x10000 ? "on" : "off", st & 0x20000 ? "yes" : "no", pad_run_active() ? "on" : "off"); }
}

// ---- physical controls vs touch screen ----
// While the physical controls are used, the game's touch icons (Bomb, Pause, Open/Close, Shot ON/OFF) are hidden:
// each icon has an "enabled" halfword in two arrays at 0x20b904 / 0x20b914 (written by 0x148d8; the icon sprites
// are only updated for enabled buttons, 0x29672...). The first touch on the screen brings them back.
static int g_physical = 1;
static uint8_t g_hidden_mask;
void pad_set_physical(int p) { if (p != g_physical) { g_physical = p; dslog("controls: %s", p ? "physical (touch icons hidden)" : "touch screen (touch icons shown)"); } }
int pad_physical(void) { return g_physical; }
static void icons_update(void) {
  volatile uint16_t *a = (volatile uint16_t *)G(0x20b904), *b = (volatile uint16_t *)G(0x20b914);
  int play = game_layout() == 4 && !game_paused() && game_buttons_on();
  extern int gfx_orient(void);
  // (up to 1.1: not in TATE, "played on the touch screen". 1.11: also in TATE, for controllers and the turned d-pad /
  // stick, GitHub issue #2: the first touch brings the icons back, as in YOKO)
  int phys = g_physical; (void)gfx_orient;
  if (phys && play) {
    for (int i = 0; i < 8; i++) if (a[i]) { a[i] = 0; b[i] = 0; g_hidden_mask |= 1 << i; }
  } else if (!phys && g_hidden_mask) {
    if (play) for (int i = 0; i < 8; i++) if (g_hidden_mask & (1 << i)) { a[i] = 1; b[i] = 1; }
    g_hidden_mask = 0;
  }
}
int pad_game_paused(void) { return game_layout() == 4 && game_paused(); }
int pad_layout(void) { return game_layout(); }
// Menus (and pause, Continue, Game Over, epilogue): the physical controls drive an on-screen pointer (input.c).
int pad_pointer_mode(void) { extern int gfx_orient(void); return !gfx_orient() && !pad_in_play() && !(game_layout() == 4 && !game_paused()); }
// Gameplay screens without movement and without a menu (stage results "Touch Screen", deaths, stage intro).
int pad_idle_in_run(void) { return game_layout() == 4 && !game_paused() && !pad_in_play(); }
static int g_pause_req;
void pad_request_pause(void) { g_pause_req = 2; }

// SELECT + L (YOKO <-> TATE): Auto Shot off and the Open/Close icon back to its state at the start of the run. In
// YOKO the touch icons are hidden, so a "Close" (laser) left from touch play could not be undone (user, build 19).
// Auto Shot follows the screen: ON in TATE (touch play, as on the iPhone, where the game's own Shot OFF option still
// works), OFF in YOKO (physical buttons). The Auto Shot button still toggles it in both.
void pad_orient_changed(void) {
  extern int gfx_orient(void);
  pad_set_autoshot(gfx_orient() ? 1 : 0);
  if (g_oc_valid && g_oc_obj) *(volatile uint16_t *)(g_oc_obj + 0xc0) = g_oc_default;
  dslog("controls: orientation changed -> Auto Shot %s, Open/Close reset%s", g_autoshot ? "on" : "off", g_oc_valid ? "" : " (no run yet)");
}
// called by input.c once per frame
void pad_update(uint32_t buttons, int lx, int ly) {
  static uint32_t prev_held, prev_buttons;
  g_frame++;
  log_state_changes();
  int dx = 0, dy = 0, src = 0;
  uint32_t dpad = buttons & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP | SCE_CTRL_DOWN);
  if (dpad) {                      // the d-pad has priority over the stick
    src = 1;
    if (buttons & SCE_CTRL_LEFT) dx = -1; else if (buttons & SCE_CTRL_RIGHT) dx = 1;
    if (buttons & SCE_CTRL_UP) dy = -1; else if (buttons & SCE_CTRL_DOWN) dy = 1;
  } else {                         // stick: 8 directions by angle (45 degree sectors), round dead zone
    int ax = lx - 128, ay = ly - 128, aax = ax < 0 ? -ax : ax, aay = ay < 0 ? -ay : ay;
    if (ax * ax + ay * ay > 56 * 56) {
      src = 2;
      if (aax * 1000 > aay * 414) dx = ax < 0 ? -1 : 1;   // tan(22.5) = 0.414
      if (aay * 1000 > aax * 414) dy = ay < 0 ? -1 : 1;
    }
  }
  if (dx != g_dirx || dy != g_diry) { static int n; if (n < 40) { n++;
    dslogv("controls: direction %+d,%+d (%s, stick %d,%d)", dx, dy, src == 1 ? "d-pad" : src == 2 ? "stick" : "released", lx, ly); } }
  g_dirx = dx; g_diry = dy;
  uint32_t h = 0;
  // Buttons from the Options Menu (overlay.c, options.txt). Defaults: x Shot, o Bomb, [] Full Auto, /\ Auto Shot, R Rapid.
  extern uint32_t ov_btn(int); extern int ov_tt(void), ov_iv(void);
  if (buttons & ov_btn(0)) h |= 0x10;   // Shot (hold = laser)
  if (buttons & ov_btn(1)) h |= 0x20;   // Bomb
  if (buttons & ov_btn(2)) h |= 0x40;   // Full Auto
  // Rapid Shot: Shot pressed for "trigger time" game frames, released for "interval" game frames, repeated (PC / Xbox
  // 360 option). One setting for all ships, chosen by the player in the menu (S-Power 3/2 confirmed for the Super
  // Shot in build 16). The counter advances once per GAME frame (+[GameMain MainLoop]), not per input poll.
  { extern volatile uint32_t g_mainloop_count;
    static uint32_t last_ml; static int phase;
    int on = ov_tt(), off = ov_iv();
    if (buttons & ov_btn(4)) {
      if (g_mainloop_count != last_ml) { if (!g_rapid_held) phase = 0; else phase = (phase + 1) % (on + off); last_ml = g_mainloop_count; }
      g_rapid_held = 1;
      if (phase < on) h |= 0x10;
    } else g_rapid_held = 0;
  }
  // Auto Shot on/off (the iOS automatic Full Auto), for tired fingers; no on-screen notice, not saved.
  { uint32_t ab = ov_btn(3);
    if (ab && (buttons & ab) && !(prev_buttons & ab) && !(buttons & SCE_CTRL_SELECT) && pad_in_play()) pad_set_autoshot(!g_autoshot); }
  if (buttons & SCE_CTRL_SELECT) h = 0;          // SELECT combos are for the port
  // "pressed this frame" edges are kept until the game has run a frame: with more input polls than game frames, an
  // edge seen by one poll was overwritten by the next one (short Rapid Shot presses could be lost).
  { extern volatile uint32_t g_mainloop_count; static uint32_t trig_ml;
    uint32_t e = h & ~prev_held;
    if (g_mainloop_count != trig_ml) { trig_ml = g_mainloop_count; g_trig = e; } else g_trig |= e; }
  g_held = h; prev_held = h; prev_buttons = buttons;
  // START = the game's own PAUSE button (bit 0x200 of the pressed word, read by +[GameMain MainLoop] at 0x28326);
  // works with the icon hidden. Before: a synthetic tap on the icon.
  if (g_pause_req > 0) { g_trig |= 0x200; g_pause_req--; }
  icons_update();
}

// ---- replacements for the game's getters (reached through ARM thunks + realign_call) ----
uint32_t pad_held_c(int idx) {
  uint32_t v = (uint32_t)G32(0x20b760 + idx * 4);
  return idx == 0 && pad_in_play() ? v | g_held : v;
}
uint32_t pad_trig_c(int idx) {
  uint32_t v = (uint32_t)G32(0x20b770 + idx * 4);
  if (idx != 0) return v;
  return v | (pad_in_play() ? g_trig : 0) | (g_trig & 0x200);   // START works also while Reco is not moving
}
static int sens_scale(void) {   // the game's touch sensitivity divisor (same code as 0x3cd42)
  volatile int32_t *p = (volatile int32_t *)(uintptr_t)*(volatile uint32_t *)G(0x118070);
  int v = p ? *p : 0;
  return v == 1 ? 120 : v == 2 ? 133 : 100;
}
static int32_t drag_for(int dir, int other, int32_t speed) {
  if (!dir) return 0;
  int64_t t = (int64_t)speed * (other ? 2896 : 4096);   // wanted movement, 16.16 arcade units (the arcade's sine table)
  // The game does "drag * 100 / divisor" with an integer division that truncates towards 0: the smallest drag whose
  // result is exactly t is ceil(t * divisor / 100) (build 21; up to 1.0 it truncated, up to 1/65536 px short per frame).
  int64_t d = (t * sens_scale() + 99) / 100;
  return (int32_t)(dir < 0 ? -d : d);
}
// The game halves the drag (0x3cd74: "bl 0xd0c7c; cmp r0, #1; asrge") on a Retina iPhone or an iPad; 0xd0c7c caches
// its device class at 0x206bcc (4 = not decided yet). Logged only.
static int device_class(void) { return *(volatile int32_t *)G(0x206bcc); }
// ---- measurements (build 21): screen crossings and the laser delay, compared with the PC version ----
// PC videos (OBS, 60 fps): shot / laser speed S 3.08 / 1.64, M 2.64 / 1.44, W 2.13 / 1.18 px per frame, the same as
// the iOS table at 0xfcf30 (S 50/26, M 42/22, W 34/18 in 1/16 px). Player x = state+8 (16.16, kept in 8..232).
static void measure_crossing(uint8_t *state, int32_t speed) {
  static int dir; static int32_t x0, lastx, spd0; static uint32_t ml0, upd, still, nlog;
  extern volatile uint32_t g_mainloop_count;
  int32_t x = *(int32_t *)(state + 8);   // position before this update moves it
  if (dir && upd) { if (x == lastx) still++; else still = 0; }
  int want = (g_dirx && !g_diry) ? g_dirx : 0;
  if (dir && (want != dir || still >= 3)) {
    uint32_t frames = g_mainloop_count - ml0; int32_t dist = x - x0; if (dist < 0) dist = -dist;
    if (still >= 3) { upd -= still; frames -= still; }   // build 22: the frames already stopped at the border do not count
    if (upd >= 10 && nlog < 200) { nlog++;
      dslogv("measure: crossing %s, %s: %.2f px in %u game frames / %u player updates = %.3f px per update "
            "(speed at start %d/16 = %.3f, ship %c)%s", dir > 0 ? "right" : "left",
            *(int32_t *)(state + 0xcc) ? "laser" : "shot", dist / 65536.0, frames, upd, dist / 65536.0 / upd,
            spd0, spd0 / 16.0, g_ship_shot_speed == 50 ? 'S' : g_ship_shot_speed == 42 ? 'M' : g_ship_shot_speed == 34 ? 'W' : '?',
            still >= 3 ? " (stopped at the border)" : ""); }
    dir = 0;
  }
  if (!dir && want && still < 3) { dir = want; x0 = x; ml0 = g_mainloop_count; upd = 0; still = 0; spd0 = speed; }
  if (!want) still = 0;
  if (dir) upd++;
  lastx = x;
}
static void measure_laser(uint8_t *state) {   // player updates with Shot (A) held until the laser flag (+0xcc) is set
  static uint32_t held_upd, nlog; static int was_laser;
  int a = ((uint32_t)G32(0x20b760) | g_held) & 0x10, laser = *(int32_t *)(state + 0xcc) != 0;
  if (a) held_upd++; else held_upd = 0;
  if (laser && !was_laser && held_upd && nlog < 40) { nlog++;
    dslogv("measure: laser started after %u player updates with Shot held (iOS code: 16; counter +0xd0 = %d)",
          held_upd, *(int32_t *)(state + 0xd0)); }
  was_laser = laser;
}
int32_t pad_dx_c(uint8_t *state, uint32_t lr) {
  int32_t v = G32(0x20b8a8);
  uint32_t site = GAMEADDR(lr);
  if (site == 0x3cd6d) {            // -[player move]: gameplay frame
    g_play_tick = g_frame;
    int32_t speed = *(int32_t *)(state + 0x18);
    g_ship_shot_speed = *(int32_t *)(state + 0x1c);
    // Open/Close icon state of the player (halfword +0xc0 of the object at state+0x4c, getter 0x4353c): its value at
    // the start of each run is kept, to restore it when the screen orientation changes (see pad_orient_changed).
    { uint8_t *o = *(uint8_t **)(state + 0x4c); static int run_seen;
      int run = pad_run_active();
      if (o && run && !run_seen) { g_oc_obj = o; g_oc_default = *(volatile uint16_t *)(o + 0xc0); g_oc_valid = 1;
        dslogv("controls: Open/Close state at run start %u", g_oc_default); }
      if (o) g_oc_obj = o;
      run_seen = run; }
    g_last_dx = drag_for(g_dirx, g_diry, speed); g_last_dy = -drag_for(g_diry, g_dirx, speed);   // the game's drag Y is inverted (build 7: up/down swapped)
    static int logged; if (!logged && (g_dirx || g_diry)) { logged = 1;
      dslog("controls: physical movement active (arcade speed %d/16 px per frame, sensitivity %d, device class %d: drag "
            "halved by the game %s)", speed, sens_scale(), device_class(), device_class() >= 1 && device_class() <= 3 ? "possibly (check the crossings)" : "no"); }
    measure_crossing(state, speed); measure_laser(state);
    return v + g_last_dx;
  }
  if (site == 0x3ee7d) return v + (pad_in_play() ? g_last_dx : 0);
  return v;
}
int32_t pad_dy_c(uint8_t *state, uint32_t lr) {
  int32_t v = G32(0x20b8ac);
  uint32_t site = GAMEADDR(lr);
  if (site == 0x3cd73 || site == 0x3ee8d) return v + (pad_in_play() ? g_last_dy : 0);
  return v;
}

__asm__(
  ".arm\n .align 2\n"
  ".global pad_th_held\n pad_th_held:\n  ldr r12, =pad_held_c\n  b realign_call\n"
  ".global pad_th_trig\n pad_th_trig:\n  ldr r12, =pad_trig_c\n  b realign_call\n"
  ".global pad_th_dx\n pad_th_dx:\n  mov r0, sl\n  mov r1, lr\n  ldr r12, =pad_dx_c\n  b realign_call\n"
  ".global pad_th_dy\n pad_th_dy:\n  mov r0, sl\n  mov r1, lr\n  ldr r12, =pad_dy_c\n  b realign_call\n"
  ".ltorg\n .thumb\n");
void pad_th_held(void), pad_th_trig(void), pad_th_dx(void), pad_th_dy(void);

// Replaces a 16-byte getter with "ldr.w pc, [pc, #0]; .word target" (target in ARM state).
static int hook(uint32_t addr, void *target, const uint8_t *expect, int n) {
  uint8_t *p = (uint8_t *)G(addr);
  if (memcmp(p, expect, n)) { dslog("[warning] controls: unexpected code at game+%#x, hook not installed", addr); return 0; }
  static const uint8_t ldrpc[4] = {0xdf, 0xf8, 0x00, 0xf0};
  memcpy(p, ldrpc, 4); uint32_t t = (uint32_t)(uintptr_t)target; memcpy(p + 4, &t, 4);
  return 1;
}
// ---- auto shot ----
// iOS fires on its own: in touch mode (player flag +0x91) -[player move] ORs 0x40 (C = Full Auto) into the held and
// pressed words unless the Shot OFF icon state (+0xbe, getter 0x43528) is set: "orr r0, r0, #0x40" at 0x3cbfc and
// 0x3cc06. Turning auto shot off rewrites both immediates to 0 (orr r0, r0, #0 = no change); everything else, including
// the Shot ON/OFF icon and Open/Close, is untouched. With it off, the player fires with x / [] / R / L.
#define AUTOSHOT_FILE GAME_DIR "/autoshot.txt"
// g_autoshot (declared above): off at every start (physical controls)
static const uint32_t autoshot_sites[2] = {0x3cbfc, 0x3cc06};
static int autoshot_write(int on) {
  for (int i = 0; i < 2; i++) {
    uint8_t *p = (uint8_t *)G(autoshot_sites[i]);
    if (p[0] != 0x40 || p[1] != 0xf0 || p[3] != 0x00 || (p[2] != 0x40 && p[2] != 0x00)) {
      dslog("[warning] auto shot: unexpected code at game+%#x, left as is", autoshot_sites[i]); return 0; }
  }
  for (int i = 0; i < 2; i++) ((uint8_t *)G(autoshot_sites[i]))[2] = on ? 0x40 : 0x00;
  return 1;
}
int pad_autoshot_on(void) { return g_autoshot; }
void pad_set_autoshot(int on) {   // at run time (triangle): patch and flush; not saved
  if (!autoshot_write(on)) return;
  for (int i = 0; i < 2; i++) kuKernelFlushCaches((void *)G(autoshot_sites[i]), 4);
  g_autoshot = on;
  dslog("auto shot: %s", on ? "on" : "off");
}
void pad_patch_code(void) {   // called by the loader before the instruction cache is flushed
  // original bytes of each getter in 1.0.8 (checked before patching)
  static const uint8_t dx[16] = {0x46,0xf2,0x68,0x40,0xc0,0xf2,0x1f,0x00,0x78,0x44,0x00,0x68,0x70,0x47,0x00,0xbf};
  static const uint8_t dy[16] = {0x46,0xf2,0x5c,0x40,0xc0,0xf2,0x1f,0x00,0x78,0x44,0x00,0x68,0x70,0x47,0x00,0xbf};
  static const uint8_t pd[16] = {0x46,0xf2,0x00,0x31,0xc0,0xf2,0x1f,0x01,0x79,0x44,0x51,0xf8,0x20,0x00,0x70,0x47};
  { void bugfix_patch_code(void); bugfix_patch_code(); }   // fixes for bugs of the game itself (mushi.c)
  int ok = hook(0x15434, pad_th_dx, dx, 16) + hook(0x15444, pad_th_dy, dy, 16) +
           hook(0x15454, pad_th_held, pd, 16) + hook(0x15464, pad_th_trig, pd, 16);
  sceIoRemove(AUTOSHOT_FILE);   // (builds 9-13 saved it; now always off at start)
  // off in YOKO, on in TATE (touch play, as on the iPhone); input_init has already read the orientation
  { extern int gfx_orient(void); g_autoshot = gfx_orient() ? 1 : 0;
    if (autoshot_write(g_autoshot)) dslog("auto shot: %s at start (Auto Shot button to change)", g_autoshot ? "on" : "off"); }
  dslog("controls: %d of 4 input hooks installed (d-pad/stick move, x Shot, o Bomb, [] Full Auto, buttons from the Options Menu)", ok);
}
