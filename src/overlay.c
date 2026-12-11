// Options overlay (port menu; "Controls" up to 1.0): opened by pressing and releasing SELECT alone. Styled after the "Controller" screen
// of the PC / Xbox 360 versions (green board, brown frame, spaced capitals, [button] column, yellow selection).
// The panel is drawn on the CPU into an RGBA image (only when something changes) and shown by gl.c, upright in
// YOKO and in TATE. Settings are kept in ux0:data/mushihimesama/options.txt (controls.txt up to 1.0).
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include "ds.h"
#include "font.h"

// Panel size: the Options Menu, or the Highscores screen (build 24)
#define MENU_W 520
#define MENU_H 532
#define HS_W 900
#define HS_H 516
#define MU_W 660     // Stage Music panel (1.1)
#define MU_H 530     // (520 in 1.1 test1-2; one more row: ENDING)
static int PW = MENU_W, PH = MENU_H;
void ov_size(int *w, int *h) { *w = PW; *h = PH; }
enum { A_SHOT, A_BOMB, A_FULL, A_AUTO, A_RAPID, NACT };
static const uint32_t g_def_btn[NACT] = {SCE_CTRL_CROSS, SCE_CTRL_CIRCLE, SCE_CTRL_SQUARE, SCE_CTRL_TRIANGLE, SCE_CTRL_RTRIGGER};
static uint32_t g_btn[NACT]; static int g_tt = 3, g_iv = 2, g_hide_touch_icons;
static int g_unlock, g_unlock_start;   // UNLOCK ALL (build 24): read by mushi.c at start (needs a restart)
int ov_unlock_all(void) { return g_unlock_start; }
// TEST BUILDS: test_infinite_lives=off|on|boss1|boss2 in options.txt (as Futari's bar2 / bar3): on = never lose a life;
// boss1 = until the stage 5 boss appears; boss2 = until the True Last Boss appears (then lives count again, so a
// Game Over can be tested there). Default on in test builds. Read at start.
static int g_tlives = TEST_BUILD ? 1 : 0;   // (release: always off, the key is neither read nor written)
 static const char *const g_tl_name[4] = {"off", "on", "boss1", "boss2"};
int ov_test_lives(void) { return g_tlives; }
// STAGE MUSIC (1.1): per game track, which album replaces it: 0 Normal (the game's own music), 1 Matsuri (Cave Festival
// ver1.5 Arrange Album), 2 Arrange (Special Arrange Album). Game Over/Continue and the ending always stay original (user).
// Read by music.c each time the game starts a track, so a change applies from the next track.
// ENDING added in 1.1 test3 (user); Game Over / Continue still always original.
enum { MU_SELECT, MU_S1, MU_S2, MU_S3, MU_S4, MU_S5, MU_BOSS, MU_LAST, MU_TLB, MU_CLEAR, MU_ENDING, NMU };
static int g_mus[NMU];
static const char *const g_mu_key[NMU] = {"music_select", "music_stage1", "music_stage2", "music_stage3", "music_stage4",
                                          "music_stage5", "music_boss", "music_lastboss", "music_truelastboss", "music_stageclear",
                                          "music_ending"};
static const char *const g_alb_key[3] = {"normal", "matsuri", "arrange"};
int ov_music(int t) { return t >= 0 && t < NMU ? g_mus[t] : 0; }
static const uint32_t ASSIGNABLE = SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
#define CFG GAME_DIR "/options.txt"
#define CFG_OLD GAME_DIR "/controls.txt"   // up to 1.0 (renamed with the menu, user: 1.01)

uint32_t ov_btn(int a) { return a >= 0 && a < NACT ? g_btn[a] : 0; }
int ov_tt(void) { return g_tt; }
int ov_iv(void) { return g_iv; }

static const struct { const char *name; uint32_t b; } g_names[] = {
  {"CROSS", SCE_CTRL_CROSS}, {"CIRCLE", SCE_CTRL_CIRCLE}, {"SQUARE", SCE_CTRL_SQUARE}, {"TRIANGLE", SCE_CTRL_TRIANGLE},
  {"L", SCE_CTRL_LTRIGGER}, {"R", SCE_CTRL_RTRIGGER}, {"NONE", 0}};
static const char *g_keys[NACT] = {"shot", "bomb", "full_auto", "auto_shot", "rapid_shot"};
static const char *bname(uint32_t b) { for (unsigned i = 0; i < sizeof g_names / sizeof g_names[0]; i++) if (g_names[i].b == b) return g_names[i].name; return "NONE"; }
static void defaults(void) { memcpy(g_btn, g_def_btn, sizeof g_btn); g_tt = 3; g_iv = 2; g_hide_touch_icons = 0; }   // music has its own Default Settings
static void cfg_save(void) {
  SceUID fd = sceIoOpen(CFG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); if (fd < 0) return;
  char o[768]; int n = 0;
  for (int a = 0; a < NACT; a++) n += snprintf(o + n, sizeof o - n, "%s=%s\n", g_keys[a], bname(g_btn[a]));
  n += snprintf(o + n, sizeof o - n, "trigger_time=%d\ninterval=%d\nunlock_all=%s\nhide_touch_icons=%s\n",
                g_tt, g_iv, g_unlock ? "on" : "off", g_hide_touch_icons ? "on" : "off");
  for (int t = 0; t < NMU; t++) n += snprintf(o + n, sizeof o - n, "%s=%s\n", g_mu_key[t], g_alb_key[g_mus[t]]);
  if (TEST_BUILD) n += snprintf(o + n, sizeof o - n, "test_infinite_lives=%s\n", g_tl_name[g_tlives]);
  sceIoWrite(fd, o, n); sceIoClose(fd);
}
void ov_init(void) {
  defaults();
  char b[1024] = {0}; SceUID fd = sceIoOpen(CFG, SCE_O_RDONLY, 0); int migrated = 0;
  if (fd < 0 && (fd = sceIoOpen(CFG_OLD, SCE_O_RDONLY, 0)) >= 0) migrated = 1;   // settings of 1.0 are kept
  if (fd >= 0) {
    sceIoRead(fd, b, sizeof b - 1); sceIoClose(fd);
    for (char *l = b; l && *l; ) {
      char k[32], v[32];
      if (sscanf(l, " %31[^=]=%31s", k, v) == 2) {
        for (int a = 0; a < NACT; a++) if (!strcmp(k, g_keys[a]))
          for (unsigned i = 0; i < sizeof g_names / sizeof g_names[0]; i++) if (!strcmp(v, g_names[i].name)) g_btn[a] = g_names[i].b;
        int x = atoi(v);
        if (!strcmp(k, "trigger_time") && x >= 1 && x <= 30) g_tt = x;
        if (!strcmp(k, "interval") && x >= 1 && x <= 30) g_iv = x;
        if (!strcmp(k, "unlock_all")) g_unlock = !strcmp(v, "on");
        if (!strcmp(k, "hide_touch_icons")) g_hide_touch_icons = !strcmp(v, "on");
        for (int t = 0; t < NMU; t++) if (!strcmp(k, g_mu_key[t])) for (int a = 0; a < 3; a++) if (!strcmp(v, g_alb_key[a])) g_mus[t] = a;
        if (TEST_BUILD && !strcmp(k, "test_infinite_lives")) for (int i = 0; i < 4; i++) if (!strcmp(v, g_tl_name[i])) g_tlives = i;
      }
      l = strchr(l, '\n'); if (l) l++;
    }
  }
  g_unlock_start = g_unlock;
  if (migrated) { cfg_save(); sceIoRemove(CFG_OLD); dslog("options: controls.txt of 1.0 moved to options.txt"); }
  sceIoRemove(GAME_DIR "/rapid.txt");   // (build 17: per-ship Rapid Shot file, replaced by this menu)
  dslog("controls: shot %s, bomb %s, full auto %s, auto shot %s, rapid shot %s (%d/%d), hide touch icons %s - SELECT opens the Options Menu",
        bname(g_btn[0]), bname(g_btn[1]), bname(g_btn[2]), bname(g_btn[3]), bname(g_btn[4]), g_tt, g_iv,
        g_hide_touch_icons ? "on" : "off");
  char m[160]; int n = 0; for (int t = 0; t < NMU; t++) n += snprintf(m + n, sizeof m - n, "%s%c", t ? " " : "", "NMA"[g_mus[t]]);
  dslog("stage music (select s1-s5 boss last tlb clear ending; N normal M matsuri A arrange): %s", m);
}

// ---- state ----
static int g_open, g_sel, g_wait, g_dirty = 1, g_changed;
enum { R_SHOT, R_BOMB, R_FULL, R_AUTO, R_RAPID, R_TT, R_IV, R_UNLOCK, R_HISCORE, R_MUSIC, R_HIDE_TOUCH_ICONS, R_DEF, R_BACK, NROW };
// Highscores screen (build 24): g_hs 0 closed, 1 table, 2 reset question; page = difficulty g_hd (0-3), mode g_hm (0-2)
static int g_hs, g_hd, g_hm, g_hq;
static void hs_open(void) {
  void hs_page(int *, int *); hs_page(&g_hd, &g_hm);
  g_hs = 1; g_hq = 2; PW = HS_W; PH = HS_H; g_dirty = 1; dslog("highscores: open");
}
static void hs_close(void) { g_hs = 0; PW = MENU_W; PH = MENU_H; g_dirty = 1; dslog("highscores: closed"); }
// Stage Music panel (1.1): g_mu 0 closed, 1 open; rows: All Music, the NMU tracks, Default Settings, Back
enum { M_ALL, M_TRACK0, M_DEF = M_TRACK0 + NMU, M_BACK, NMROW };
static int g_mu, g_msel;
// album of All Music: the common value, or -1 = Mixed (rows with different albums)
static int mu_all(void) { for (int t = 1; t < NMU; t++) if (g_mus[t] != g_mus[0]) return -1; return g_mus[0]; }
// found on the memory card (music.c; 1 if the album's file for this track was recognised; Normal is always available)
int music_have(int track, int album);
static void mu_open(void) { g_mu = 1; g_msel = M_ALL; PW = MU_W; PH = MU_H; g_dirty = 1; dslog("stage music: open"); }
static void mu_close(void) {
  g_mu = 0; PW = MENU_W; PH = MENU_H; g_dirty = 1;
  char m[64]; int n = 0; for (int t = 0; t < NMU; t++) n += snprintf(m + n, sizeof m - n, "%s%c", t ? " " : "", "NMA"[g_mus[t]]);
  dslog("stage music: closed (%s)", m);
}
static void mu_step(int row, int d) {   // LEFT/RIGHT (d -1/+1) or X (+1) on a row
  if (row == M_ALL) { int a = mu_all(); a = a < 0 ? (d > 0 ? 0 : 2) : (a + d + 3) % 3; for (int t = 0; t < NMU; t++) g_mus[t] = a; }
  else if (row < M_DEF) { int t = row - M_TRACK0; g_mus[t] = (g_mus[t] + d + 3) % 3; }
  else return;
  g_changed = 1; g_dirty = 1;
}
int ov_is_open(void) { return g_open; }
int ov_hide_touch_icons(void) { return g_hide_touch_icons; }
void ov_open(void) { if (!g_open) { g_open = 1; g_sel = 0; g_wait = 0; g_dirty = 1; g_changed = 0; dslog("Options Menu: open"); } }
static void ov_close(void) { if (g_hs) hs_close(); if (g_mu) mu_close(); g_open = 0; g_wait = 0; if (g_changed) cfg_save();
  dslog("Options Menu: closed%s%s", g_changed ? " (saved)" : "", g_unlock != g_unlock_start ? " - unlock all changes after restarting the game" : ""); }
static void assign(int a, uint32_t b) {
  for (int o = 0; o < NACT; o++) if (o != a && g_btn[o] == b) g_btn[o] = g_btn[a];   // swap with the action that had it
  g_btn[a] = b; g_changed = 1;
}
static void activate(int row) {
  if (row <= R_RAPID) { g_wait = 1; }
  else if (row == R_TT) { g_tt = g_tt % 15 + 1; g_changed = 1; }
  else if (row == R_IV) { g_iv = g_iv % 15 + 1; g_changed = 1; }
  else if (row == R_UNLOCK) { g_unlock = !g_unlock; g_changed = 1; dslog("unlock all: %s (after restarting the game; the game's save is never changed)", g_unlock ? "ON" : "OFF"); }
  else if (row == R_HIDE_TOUCH_ICONS) { g_hide_touch_icons = !g_hide_touch_icons; g_changed = 1; dslog("hide touch icons while using touch screen: %s", g_hide_touch_icons ? "ON" : "OFF"); }
  else if (row == R_HISCORE) { hs_open(); return; }
  else if (row == R_MUSIC) { mu_open(); return; }
  else if (row == R_DEF) { defaults(); g_changed = 1; }
  else if (row == R_BACK) ov_close();
  g_dirty = 1;
}
// Buttons while the menu is open (raw Vita buttons, not turned in TATE). Returns 1: the input was used here.
int ov_buttons(uint32_t held, uint32_t pressed) {
  if (!g_open) return 0;
  static int rep;
  if (held & SCE_CTRL_SELECT) return 1;   // SELECT combos (screenshot) are not menu input
  if (g_hs == 2) {   // reset question: 0 this difficulty, 1 all difficulties, 2 cancel
    if (pressed & SCE_CTRL_UP) { g_hq = (g_hq + 2) % 3; g_dirty = 1; }
    if (pressed & SCE_CTRL_DOWN) { g_hq = (g_hq + 1) % 3; g_dirty = 1; }
    if (pressed & SCE_CTRL_CROSS) { void hs_reset(int); if (g_hq < 2) hs_reset(g_hq == 0 ? g_hd : -1); g_hs = 1; g_dirty = 1; }
    else if (pressed & SCE_CTRL_CIRCLE) { g_hs = 1; g_dirty = 1; }
    return 1;
  }
  if (g_hs == 1) {
    if (pressed & SCE_CTRL_LTRIGGER) { g_hd = (g_hd + 3) % 4; g_dirty = 1; }
    if (pressed & SCE_CTRL_RTRIGGER) { g_hd = (g_hd + 1) % 4; g_dirty = 1; }
    if (pressed & SCE_CTRL_LEFT) { g_hm = (g_hm + 2) % 3; g_dirty = 1; }
    if (pressed & SCE_CTRL_RIGHT) { g_hm = (g_hm + 1) % 3; g_dirty = 1; }
    if (pressed & SCE_CTRL_TRIANGLE) { g_hs = 2; g_hq = 2; g_dirty = 1; }
    else if (pressed & SCE_CTRL_CIRCLE) hs_close();
    return 1;
  }
  if (g_mu) {
    static int mrep; uint32_t mud = held & (SCE_CTRL_UP | SCE_CTRL_DOWN); int ms = 0;
    if (pressed & SCE_CTRL_UP) ms = -1; else if (pressed & SCE_CTRL_DOWN) ms = 1;
    else if (mud && ++mrep > 20 && mrep % 5 == 0) ms = (held & SCE_CTRL_UP) ? -1 : 1;
    if (!mud) mrep = 0;
    if (ms) { g_msel = (g_msel + ms + NMROW) % NMROW; g_dirty = 1; }
    if (pressed & SCE_CTRL_LEFT) mu_step(g_msel, -1); else if (pressed & SCE_CTRL_RIGHT) mu_step(g_msel, 1);
    if (pressed & SCE_CTRL_CROSS) {
      if (g_msel == M_DEF) { memset(g_mus, 0, sizeof g_mus); g_changed = 1; g_dirty = 1; }
      else if (g_msel == M_BACK) mu_close(); else mu_step(g_msel, 1);
    } else if (pressed & SCE_CTRL_CIRCLE) mu_close();
    return 1;
  }
  if (g_wait) {
    uint32_t b = pressed & ASSIGNABLE;
    if (b) { b &= -b; assign(g_sel, b); g_wait = 0; g_dirty = 1; }
    return 1;
  }
  uint32_t ud = held & (SCE_CTRL_UP | SCE_CTRL_DOWN);
  int step = 0;
  if (pressed & SCE_CTRL_UP) step = -1; else if (pressed & SCE_CTRL_DOWN) step = 1;
  else if (ud && ++rep > 20 && rep % 5 == 0) step = (held & SCE_CTRL_UP) ? -1 : 1;
  if (!ud) rep = 0;
  if (step) { g_sel = (g_sel + step + NROW) % NROW; g_dirty = 1; }
  if ((g_sel == R_TT || g_sel == R_IV) && (pressed & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT))) {
    int *v = g_sel == R_TT ? &g_tt : &g_iv; *v += (pressed & SCE_CTRL_RIGHT) ? 1 : -1;
    if (*v < 1) *v = 1; if (*v > 15) *v = 15; g_changed = 1; g_dirty = 1;
  }
  if (pressed & SCE_CTRL_CROSS) activate(g_sel);
  else if (pressed & SCE_CTRL_CIRCLE) { ov_close(); g_dirty = 1; }
  return 1;
}
// Touch on the panel (panel coordinates): a row is selected and used, as with x.
#define ROW_Y0 58
#define ROW_H 30
static int row_y(int r) { return r <= R_HIDE_TOUCH_ICONS ? ROW_Y0 + r * ROW_H : ROW_Y0 + (R_HIDE_TOUCH_ICONS + 1) * ROW_H + 20 + (r - R_DEF) * ROW_H; }
// Stage Music panel rows
#define MROW_Y0 62
#define MROW_H 28   // (30 up to 1.1 test2)
static int mrow_y(int r) { return r < M_DEF ? MROW_Y0 + r * MROW_H + (r > M_ALL ? 8 : 0) : MROW_Y0 + M_DEF * MROW_H + 24 + (r - M_DEF) * MROW_H; }
void ov_touch(float px, float py) {
  if (!g_open || g_hs || px < 0 || py < 0 || px >= PW || py >= PH) return;
  if (g_mu) {   // a row is selected and changed, as with x
    for (int r = 0; r < NMROW; r++) if (py >= mrow_y(r) - 4 && py < mrow_y(r) + MROW_H - 4) {
      g_msel = r; g_dirty = 1;
      if (r == M_DEF) { memset(g_mus, 0, sizeof g_mus); g_changed = 1; } else if (r == M_BACK) mu_close(); else mu_step(r, 1);
      return;
    }
    return;
  }
  for (int r = 0; r < NROW; r++) if (py >= row_y(r) - 4 && py < row_y(r) + ROW_H - 4) {
    if (g_wait) return;
    g_sel = r; activate(r); return;
  }
}

// ---- drawing (CPU, RGBA) ----
static uint8_t *g_px;
static void put(int x, int y, int r, int g, int b, float a) {
  if (x < 0 || y < 0 || x >= PW || y >= PH || a <= 0) return;
  uint8_t *p = g_px + (y * PW + x) * 4; if (a > 1) a = 1;
  p[0] = p[0] + (r - p[0]) * a; p[1] = p[1] + (g - p[1]) * a; p[2] = p[2] + (b - p[2]) * a; p[3] = 255;
}
static float seg_d(float px, float py, float ax, float ay, float bx, float by) {
  float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
  if (t < 0) t = 0; if (t > 1) t = 1; float ex = ax + t * dx - px, ey = ay + t * dy - py; return sqrtf(ex * ex + ey * ey);
}
// PlayStation-style button: dark disc with the coloured symbol (shoulder buttons: grey rounded key with the letter)
static void icon(int cx, int cy, uint32_t b) {
  if (b == SCE_CTRL_LTRIGGER || b == SCE_CTRL_RTRIGGER) {
    for (int y = cy - 11; y <= cy + 11; y++) for (int x = cx - 16; x <= cx + 16; x++) {
      float dx = fabsf(x - cx) - 10, dy = fabsf(y - cy) - 5, d = sqrtf(fmaxf(dx, 0) * fmaxf(dx, 0) + fmaxf(dy, 0) * fmaxf(dy, 0)) - 6;
      put(x, y, 200, 200, 205, 0.5f - d);
    }
    font_draw(g_px, PW, PH, PW * 4, b == SCE_CTRL_LTRIGGER ? "L" : "R", cx - 16, cy - 12, 32, 18, 0x303030FF, 1, 32, 1);
    return;
  }
  int r = 13, cr = 255, cg = 255, cb = 255;
  if (b == SCE_CTRL_CROSS) { cr = 120; cg = 160; cb = 255; } else if (b == SCE_CTRL_CIRCLE) { cr = 255; cg = 95; cb = 95; }
  else if (b == SCE_CTRL_SQUARE) { cr = 235; cg = 130; cb = 210; } else if (b == SCE_CTRL_TRIANGLE) { cr = 60; cg = 220; cb = 175; }
  for (int y = cy - r - 1; y <= cy + r + 1; y++) for (int x = cx - r - 1; x <= cx + r + 1; x++) {
    float d = sqrtf((x - cx) * (x - cx) + (y - cy) * (y - cy));
    put(x, y, 230, 230, 230, r + 0.5f - d);          // light rim
    put(x, y, 35, 35, 40, r - 1.5f - d);             // dark disc
    float s = 1e9f;
    if (b == SCE_CTRL_CROSS) s = fminf(seg_d(x, y, cx - 6, cy - 6, cx + 6, cy + 6), seg_d(x, y, cx - 6, cy + 6, cx + 6, cy - 6));
    else if (b == SCE_CTRL_CIRCLE) s = fabsf(d - 6.5f);
    else if (b == SCE_CTRL_SQUARE) { float ax = fabsf(x - cx), ay = fabsf(y - cy); s = fabsf(fmaxf(ax, ay) - 5.5f); }
    else if (b == SCE_CTRL_TRIANGLE) { float t0x = cx, t0y = cy - 7, t1x = cx - 7, t1y = cy + 5, t2x = cx + 7, t2y = cy + 5;
      s = fminf(seg_d(x, y, t0x, t0y, t1x, t1y), fminf(seg_d(x, y, t1x, t1y, t2x, t2y), seg_d(x, y, t2x, t2y, t0x, t0y))); }
    if (s < 1e8f) put(x, y, cr, cg, cb, 2.0f - s);
  }
}
// spaced capitals, like the original menus
static void text(const char *t, int x, int y, float size, uint32_t rgba, int spacing) {
  char c[2] = {0, 0};
  for (; *t; t++) {
    c[0] = *t; float w, h; font_measure(c, size, 1000, 1, &w, &h);
    if (*t == ' ') w = size * 0.45f;
    font_draw(g_px, PW, PH, PW * 4, c, x + 1, y + 2, 0, size, 0x00000090, 0, 1000, 1);   // shadow
    font_draw(g_px, PW, PH, PW * 4, c, x, y, 0, size, rgba, 0, 1000, 1);
    x += (int)w + spacing;
  }
}
static void board(void) {
  // board and frame
  for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) {
    float cx = fminf(x, PW - 1 - x), cy = fminf(y, PH - 1 - y);
    uint8_t *p = g_px + (y * PW + x) * 4;
    float corner = (cx < 18 && cy < 18) ? 18 - sqrtf((18 - cx) * (18 - cx) + (18 - cy) * (18 - cy)) : fminf(cx, cy);
    if (corner < 0) { p[0] = p[1] = p[2] = 0; p[3] = 0; continue; }
    int n = ((x * 7 + y * 13) ^ (x * y)) & 3;   // light chalk grain
    if (corner < 4) { p[0] = 120 + (corner < 1.5f ? 40 : 0); p[1] = 80 + (corner < 1.5f ? 30 : 0); p[2] = 38; p[3] = 255; }
    else { p[0] = 39 + n; p[1] = 65 + n; p[2] = 38 + n; p[3] = 238; }
  }
}
static void render_menu(void) {
  uint32_t W = 0xF2F2F0FF, Y = 0xFFE628FF, G = 0xB8C8B0FF;
  text("Options", 30, 14, 22, W, 3);
  static const char *lab[NROW] = {"SHOT", "BOMB", "FULL AUTO", "AUTO SHOT ON/OFF", "RAPID SHOT", "TRIGGER TIME", "INTERVAL",
                                  "UNLOCK ALL", "HIGHSCORES", "STAGE MUSIC", "HIDE TOUCH ICONS", "Default Settings", "Back"};
  for (int r = 0; r < NROW; r++) {
    int y = row_y(r), x = (r == R_TT || r == R_IV) ? 104 : 56;
    uint32_t col = (r == g_sel) ? Y : W;
    if (r == g_sel) {   // selection glow and marker
      for (int yy = y - 2; yy < y + 26; yy++) for (int xx = x - 10; xx < x + 230; xx++) put(xx, yy, 255, 255, 200, 0.10f * (1 - fabsf((xx - x - 110) / 120.0f)));
      for (int yy = 0; yy < 14; yy++) for (int xx = 0; xx < 12; xx++) if (xx <= yy * 12 / 14 && xx <= (13 - yy) * 12 / 7) put(x - 26 + xx, y + 5 + yy, 255, 170, 30, 1);
    }
    text(lab[r], x, y, 19, col, r >= R_DEF ? 2 : 3);
    if (r <= R_RAPID) {
      text("[", 420, y, 19, W, 0); text("]", 478, y, 19, W, 0);
      if (g_wait && r == g_sel) text("?", 444, y, 19, Y, 0); else if (g_btn[r]) icon(452, y + 12, g_btn[r]); else text("-", 446, y, 19, W, 0);
    } else if (r <= R_IV) {
      char v[8]; snprintf(v, sizeof v, "%2d", r == R_TT ? g_tt : g_iv);
      text("[", 420, y, 19, W, 0); text(v, 440, y, 19, col, 2); text("]", 478, y, 19, W, 0);
    } else if (r == R_UNLOCK) {
      const char *v = g_unlock ? "ON" : "OFF";
      text("[", 420, y, 19, W, 0); text(v, g_unlock ? 438 : 432, y, 19, col, 2); text("]", 478, y, 19, W, 0);
    } else if (r == R_HIDE_TOUCH_ICONS) {
      const char *v = g_hide_touch_icons ? "ON" : "OFF";
      text("[", 420, y, 19, W, 0); text(v, g_hide_touch_icons ? 438 : 432, y, 19, col, 2); text("]", 478, y, 19, W, 0);
    }
  }
  int ly = row_y(R_DEF) - 12; for (int x = 40; x < PW - 40; x++) { put(x, ly, 230, 230, 225, 1); put(x, ly + 1, 0, 0, 0, 0.3f); }
  if (g_unlock != g_unlock_start) { text("Restart the game to apply UNLOCK ALL", 40, PH - 44, 16, Y, 1); return; }
  const char *help = g_wait ? "Press the button for this action" :
                     (g_sel == R_TT || g_sel == R_IV) ? "LEFT / RIGHT change   O back" :
                     g_sel <= R_RAPID ? "X change button   O back" : "X OK   O back";
  text(help, 40, PH - 44, 16, G, 2);
}

// ---- Highscores screen (build 24) ----
// One page per difficulty (L/R) and mode (Left/Right); All Stages records only (user). Rows: M-Power, W-Power, S-Power
// with the user's icons, score, where the game ended (text and icon: Reco for Stage n, the boss of the stage for
// Sn Boss / S5 Boss1 / S5 Boss2, the mode's clear icon for ALL) and date. Icons: app0:bezels/hs/*.png, 64x64.
#define IC 64
enum { IC_M, IC_W, IC_S, IC_STAGE, IC_B1, IC_B2, IC_B3, IC_B4, IC_B5, IC_B5_2, IC_CO, IC_CM, IC_CU, IC_N };
static uint8_t *g_ic[IC_N]; static int g_ic_tried;
static void load_icons(void) {
  if (g_ic_tried) return; g_ic_tried = 1;
  extern unsigned char *stbi_load_from_memory(const unsigned char *b, int len, int *x, int *y, int *comp, int req);
  extern void stbi_image_free(void *p);
  static const char *const name[IC_N] = {"type_m", "type_w", "type_s", "stage", "boss1", "boss2", "boss3", "boss4", "boss5",
                                         "boss5_2", "clear_original", "clear_maniac", "clear_ultra"};
  int ok = 0;
  for (int k = 0; k < IC_N; k++) {
    char path[96]; snprintf(path, sizeof path, "app0:bezels/hs/%s.png", name[k]);
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0); if (fd < 0) { dslog("[warning] highscores: %s not found", path); continue; }
    int n = sceIoLseek(fd, 0, SCE_SEEK_END); sceIoLseek(fd, 0, SCE_SEEK_SET);
    unsigned char *buf = malloc(n); sceIoRead(fd, buf, n); sceIoClose(fd);
    int w, h, ch; unsigned char *src = stbi_load_from_memory(buf, n, &w, &h, &ch, 4); free(buf);
    if (!src) { dslog("[warning] highscores: %s not readable", path); continue; }
    if (w != IC || h != IC) { dslog("[warning] highscores: %s is %dx%d, expected %dx%d", path, w, h, IC, IC); stbi_image_free(src); continue; }
    g_ic[k] = malloc(IC * IC * 4); memcpy(g_ic[k], src, IC * IC * 4); stbi_image_free(src); ok++;
  }
  dslog("highscores: %d of %d icons loaded", ok, IC_N);
}
static void blit(const uint8_t *ic, int ox, int oy) {
  if (!ic) return;
  for (int y = 0; y < IC; y++) for (int x = 0; x < IC; x++) {
    const uint8_t *q = ic + (y * IC + x) * 4; if (!q[3]) continue;
    put(ox + x, oy + y, q[0], q[1], q[2], q[3] / 255.0f);
  }
}
static int text_w(const char *t, float size, int spacing) {
  int w = 0; char c[2] = {0, 0};
  for (; *t; t++) { c[0] = *t; float cw, ch; font_measure(c, size, 1000, 1, &cw, &ch); if (*t == ' ') cw = size * 0.45f; w += (int)cw + spacing; }
  return w;
}
// text centred vertically on cy; align 0 left of x, 1 centred, 2 right of x
static void text_at(const char *t, int x, int cy, float size, uint32_t rgba, int sp, int align) {
  int w = text_w(t, size, sp), y = cy - (int)(font_line_height(size) / 2);
  text(t, align == 1 ? x - w / 2 : align == 2 ? x - w : x, y, size, rgba, sp);
}
static void rrect(int x0, int y0, int x1, int y1, float rad, int r, int g, int b, float alpha) {
  for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
    float cx = fminf(x - x0, x1 - 1 - x), cy = fminf(y - y0, y1 - 1 - y);
    float e = (cx < rad && cy < rad) ? rad - sqrtf((rad - cx) * (rad - cx) + (rad - cy) * (rad - cy)) : fminf(cx, cy);
    float cov = e + 0.5f; if (cov <= 0) continue; if (cov > 1) cov = 1;
    put(x, y, r, g, b, cov * alpha);
  }
}
static void fmt_score(uint64_t v, char *b) {
  char t[32]; int n = snprintf(t, sizeof t, "%llu", (unsigned long long)v), o = 0;
  for (int i = 0; i < n; i++) { b[o++] = t[i]; if ((n - 1 - i) % 3 == 0 && i < n - 1) b[o++] = ','; }
  b[o] = 0;
}
void hs_fmt_date(double d, char *b, int n);   // mushi.c (local time of the Vita)
// a row of tabs, right-aligned at x_right, centred on cy; the current one filled (gold, or the mode's colour)
static int tabs(const char *const *items, int n, int cur, int x_right, int cy, const uint8_t (*col)[3]) {
  int x = x_right;
  for (int i = n - 1; i >= 0; i--) {
    int w = text_w(items[i], 15, 2) + 22; x -= w;
    if (i == cur) {
      if (col) rrect(x, cy - 13, x + w, cy + 13, 6, col[i][0], col[i][1], col[i][2], 1);
      else rrect(x, cy - 13, x + w, cy + 13, 6, 214, 170, 70, 1);
      text_at(items[i], x + w / 2, cy, 15, col ? 0xFFFFFFFF : 0x202010FF, 2, 1);
    } else text_at(items[i], x + w / 2, cy, 15, 0xB8C8B0FF, 2, 1);
    x -= 6;
  }
  return x;
}
static void render_hs(void) {
  load_icons();
  uint32_t W = 0xF2F2F0FF, G = 0xB8C8B0FF;
  text("HIGHSCORES  -  ALL STAGES", 30, 16, 20, W, 2);
  static const char *const dn[4] = {"NOVICE", "NORMAL", "HARD", "HELL"}, *const mn[3] = {"Original", "Maniac", "Ultra"};
  static const uint8_t mc[3][3] = {{46, 160, 70}, {214, 96, 40}, {40, 96, 210}};   // Original green, Maniac orange, Ultra blue (user)
  int lx = tabs(dn, 4, g_hd, HS_W - 40, 30, NULL);
  text_at("L", lx - 10, 30, 15, G, 0, 1); text_at("R", HS_W - 24, 30, 15, G, 0, 1);
  lx = tabs(mn, 3, g_hm, HS_W - 40, 68, mc);
  text_at("<", lx - 10, 68, 15, G, 0, 1); text_at(">", HS_W - 24, 68, 15, G, 0, 1);
  for (int x = 26; x < HS_W - 26; x++) { put(x, 92, 230, 230, 225, 1); put(x, 93, 0, 0, 0, 0.3f); }
  text_at("SCORE", 400, 110, 13, G, 2, 2); text_at("STAGE", 440, 110, 13, G, 2, 0); text_at("DATE", 680, 110, 13, G, 2, 0);
  int hs_get(int, int, int, uint64_t *, char *, int, int *, double *);
  for (int k = 0; k < 3; k++) {
    int ry = 126 + k * 104, cy = ry + 48;
    rrect(26, ry, HS_W - 26, ry + 96, 8, 0, 0, 0, (k & 1) ? 0.10f : 0.22f);
    blit(g_ic[IC_M + k], 44, ry + 16);
    uint64_t sc; char st[24], b[40]; int info; double date;
    if (hs_get(g_hd, g_hm, k, &sc, st, sizeof st, &info, &date)) {
      fmt_score(sc, b); text_at(b, 400, cy, 30, W, 1, 2);
      int ic = info >= 1 && info <= 5 ? IC_STAGE : info >= 11 && info <= 14 ? IC_B1 + info - 11 : info == 15 ? IC_B5 :
               info == 21 ? IC_B5_2 : info == 30 ? IC_CO + g_hm : -1;
      if (ic >= 0) blit(g_ic[ic], 440, ry + 16);
      text_at(st, ic >= 0 ? 516 : 440, cy, 22, W, 2, 0);
      hs_fmt_date(date, b, sizeof b); text_at(b, 680, cy, 19, W, 1, 0);
    } else text_at("---", 400, cy, 30, G, 2, 2);
  }
  text("L/R: Difficulty    Left/Right: Mode    Triangle: Reset    O: Back", 30, HS_H - 40, 14, G, 1);
  if (g_hs == 2) {   // reset question, in a framed box in the middle
    int bw = 460, bh = 200, bx = (HS_W - bw) / 2, by = (HS_H - bh) / 2;
    rrect(bx, by, bx + bw, by + bh, 10, 120, 80, 38, 1);
    rrect(bx + 4, by + 4, bx + bw - 4, by + bh - 4, 8, 39, 65, 38, 1);
    text_at("Reset highscores?", bx + bw / 2, by + 28, 19, W, 2, 1);
    char o0[48]; snprintf(o0, sizeof o0, "This difficulty (%s)", dn[g_hd]);
    const char *opt[3] = {o0, "All difficulties", "Cancel"};
    for (int i = 0; i < 3; i++) text_at(opt[i], bx + bw / 2, by + 70 + i * 30, 17, i == g_hq ? 0xFFE628FF : W, 1, 1);
    text_at("All Stages and Score Attack records", bx + bw / 2, by + 160, 13, G, 1, 1);
    text_at("X: OK    O: Cancel", bx + bw / 2, by + 180, 13, G, 1, 1);
  }
}
// ---- Stage Music panel (1.1) ----
// Per row: < album >; a row whose album file was not found on the memory card is grey with "(File not found)" and the
// game's own music plays there (user). All Music shows "Mixed" when the rows have different albums (user).
static void render_mu(void) {
  uint32_t W = 0xF2F2F0FF, Y = 0xFFE628FF, G = 0xB8C8B0FF, D = 0x7E8A7CFF, DY = 0xC8B85AFF;
  static const char *const lab[NMROW] = {"ALL MUSIC", "SELECT", "STAGE 1", "STAGE 2", "STAGE 3", "STAGE 4", "STAGE 5", "BOSS",
                                         "LAST BOSS", "TRUE LAST BOSS", "STAGE CLEAR", "ENDING", "Default Settings", "Back"};
  static const char *const alb[3] = {"Normal", "Matsuri", "Arrange"};
  text("Stage Music", 30, 14, 22, W, 3);
  text_at("Changes apply from the next track", PW - 30, 28, 14, G, 1, 2);
  for (int r = 0; r < NMROW; r++) {
    int y = mrow_y(r), x = 56, t = r - M_TRACK0;
    int a = r == M_ALL ? mu_all() : (r < M_DEF ? g_mus[t] : 0);
    int missing = r > M_ALL && r < M_DEF && a > 0 && !music_have(t, a);
    uint32_t col = r == g_msel ? (missing ? DY : Y) : (missing ? D : W);
    if (r == g_msel) {   // selection glow and marker, as in the Options Menu
      for (int yy = y - 2; yy < y + 26; yy++) for (int xx = x - 10; xx < x + 250; xx++) put(xx, yy, 255, 255, 200, 0.10f * (1 - fabsf((xx - x - 120) / 130.0f)));
      for (int yy = 0; yy < 14; yy++) for (int xx = 0; xx < 12; xx++) if (xx <= yy * 12 / 14 && xx <= (13 - yy) * 12 / 7) put(x - 26 + xx, y + 5 + yy, 255, 170, 30, 1);
    }
    text(lab[r], x, y, 19, col, r >= M_DEF ? 2 : 3);
    if (r < M_DEF) {
      uint32_t bc = missing ? D : W;
      text_at("<", 330, y + 12, 19, bc, 0, 1); text_at(">", 474, y + 12, 19, bc, 0, 1);
      text_at(a < 0 ? "Mixed" : alb[a], 402, y + 12, 19, col, 2, 1);
      if (missing) text_at("(File not found)", 494, y + 12, 14, D, 1, 0);
    }
    if (r == M_ALL) { int ly = y + MROW_H; for (int xx = 40; xx < PW - 40; xx++) { put(xx, ly, 230, 230, 225, 0.5f); put(xx, ly + 1, 0, 0, 0, 0.2f); } }
  }
  int ly = mrow_y(M_DEF) - 12; for (int xx = 40; xx < PW - 40; xx++) { put(xx, ly, 230, 230, 225, 1); put(xx, ly + 1, 0, 0, 0, 0.3f); }
  text(g_msel < M_DEF ? "LEFT / RIGHT or X change   O back" : "X OK   O back", 40, PH - 40, 16, G, 2);
}
static void render(void) {
  if (!g_px) g_px = malloc(HS_W * HS_H * 4);
  board();
  if (g_hs) render_hs(); else if (g_mu) render_mu(); else render_menu();
}
const uint8_t *ov_pixels(int *w, int *h, int *dirty) {
  *w = PW; *h = PH; *dirty = 0;
  if (!g_open) return NULL;
  if (g_dirty) { render(); g_dirty = 0; *dirty = 1; }
  return g_px;
}
