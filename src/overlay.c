// Controls overlay (port menu): opened by pressing and releasing SELECT alone. Styled after the "Controller" screen
// of the PC / Xbox 360 versions (green board, brown frame, spaced capitals, [button] column, yellow selection).
// The panel is drawn on the CPU into an RGBA image (only when something changes) and shown by gl.c, upright in
// YOKO and in TATE. Settings are kept in ux0:data/mushihimesama/controls.txt.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <psp2/ctrl.h>
#include <psp2/io/fcntl.h>
#include "ds.h"
#include "font.h"

#define PW 520
#define PH 440
enum { A_SHOT, A_BOMB, A_FULL, A_AUTO, A_RAPID, NACT };
static const uint32_t g_def_btn[NACT] = {SCE_CTRL_CROSS, SCE_CTRL_CIRCLE, SCE_CTRL_SQUARE, SCE_CTRL_TRIANGLE, SCE_CTRL_RTRIGGER};
static uint32_t g_btn[NACT]; static int g_tt = 3, g_iv = 2;
static const uint32_t ASSIGNABLE = SCE_CTRL_CROSS | SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE | SCE_CTRL_TRIANGLE | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
#define CFG GAME_DIR "/controls.txt"

uint32_t ov_btn(int a) { return a >= 0 && a < NACT ? g_btn[a] : 0; }
int ov_tt(void) { return g_tt; }
int ov_iv(void) { return g_iv; }

static const struct { const char *name; uint32_t b; } g_names[] = {
  {"CROSS", SCE_CTRL_CROSS}, {"CIRCLE", SCE_CTRL_CIRCLE}, {"SQUARE", SCE_CTRL_SQUARE}, {"TRIANGLE", SCE_CTRL_TRIANGLE},
  {"L", SCE_CTRL_LTRIGGER}, {"R", SCE_CTRL_RTRIGGER}, {"NONE", 0}};
static const char *g_keys[NACT] = {"shot", "bomb", "full_auto", "auto_shot", "rapid_shot"};
static const char *bname(uint32_t b) { for (unsigned i = 0; i < sizeof g_names / sizeof g_names[0]; i++) if (g_names[i].b == b) return g_names[i].name; return "NONE"; }
static void defaults(void) { memcpy(g_btn, g_def_btn, sizeof g_btn); g_tt = 3; g_iv = 2; }
static void cfg_save(void) {
  SceUID fd = sceIoOpen(CFG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777); if (fd < 0) return;
  char o[256]; int n = 0;
  for (int a = 0; a < NACT; a++) n += snprintf(o + n, sizeof o - n, "%s=%s\n", g_keys[a], bname(g_btn[a]));
  n += snprintf(o + n, sizeof o - n, "trigger_time=%d\ninterval=%d\n", g_tt, g_iv);
  sceIoWrite(fd, o, n); sceIoClose(fd);
}
void ov_init(void) {
  defaults();
  char b[512] = {0}; SceUID fd = sceIoOpen(CFG, SCE_O_RDONLY, 0);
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
      }
      l = strchr(l, '\n'); if (l) l++;
    }
  }
  sceIoRemove(GAME_DIR "/rapid.txt");   // (build 17: per-ship Rapid Shot file, replaced by this menu)
  dslog("controls: shot %s, bomb %s, full auto %s, auto shot %s, rapid shot %s (%d/%d) - SELECT opens the controls menu",
        bname(g_btn[0]), bname(g_btn[1]), bname(g_btn[2]), bname(g_btn[3]), bname(g_btn[4]), g_tt, g_iv);
}

// ---- state ----
static int g_open, g_sel, g_wait, g_dirty = 1, g_changed;
enum { R_SHOT, R_BOMB, R_FULL, R_AUTO, R_RAPID, R_TT, R_IV, R_DEF, R_BACK, NROW };
int ov_is_open(void) { return g_open; }
void ov_open(void) { if (!g_open) { g_open = 1; g_sel = 0; g_wait = 0; g_dirty = 1; g_changed = 0; dslog("controls menu: open"); } }
static void ov_close(void) { g_open = 0; g_wait = 0; if (g_changed) cfg_save(); dslog("controls menu: closed%s", g_changed ? " (saved)" : ""); }
static void assign(int a, uint32_t b) {
  for (int o = 0; o < NACT; o++) if (o != a && g_btn[o] == b) g_btn[o] = g_btn[a];   // swap with the action that had it
  g_btn[a] = b; g_changed = 1;
}
static void activate(int row) {
  if (row <= R_RAPID) { g_wait = 1; }
  else if (row == R_TT) { g_tt = g_tt % 15 + 1; g_changed = 1; }
  else if (row == R_IV) { g_iv = g_iv % 15 + 1; g_changed = 1; }
  else if (row == R_DEF) { defaults(); g_changed = 1; }
  else if (row == R_BACK) ov_close();
  g_dirty = 1;
}
// Buttons while the menu is open (raw Vita buttons, not turned in TATE). Returns 1: the input was used here.
int ov_buttons(uint32_t held, uint32_t pressed) {
  if (!g_open) return 0;
  static int rep;
  if (held & SCE_CTRL_SELECT) return 1;   // SELECT combos (screenshot) are not menu input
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
#define ROW_H 33
static int row_y(int r) { return r <= R_IV ? ROW_Y0 + r * ROW_H : ROW_Y0 + 7 * ROW_H + 20 + (r - R_DEF) * ROW_H; }
void ov_touch(float px, float py) {
  if (!g_open || px < 0 || py < 0 || px >= PW || py >= PH) return;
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
static void render(void) {
  if (!g_px) g_px = malloc(PW * PH * 4);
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
  uint32_t W = 0xF2F2F0FF, Y = 0xFFE628FF, G = 0xB8C8B0FF;
  text("Controls", 30, 14, 22, W, 3);
  static const char *lab[NROW] = {"SHOT", "BOMB", "FULL AUTO", "AUTO SHOT ON/OFF", "RAPID SHOT", "TRIGGER TIME", "INTERVAL",
                                  "Default Settings", "Back"};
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
    }
  }
  int ly = row_y(R_DEF) - 12; for (int x = 40; x < PW - 40; x++) { put(x, ly, 230, 230, 225, 1); put(x, ly + 1, 0, 0, 0, 0.3f); }
  const char *help = g_wait ? "Press the button for this action" :
                     (g_sel == R_TT || g_sel == R_IV) ? "LEFT / RIGHT change   O back" :
                     g_sel <= R_RAPID ? "X change button   O back" : "X OK   O back";
  text(help, 40, PH - 44, 16, G, 2);
}
const uint8_t *ov_pixels(int *w, int *h, int *dirty) {
  *w = PW; *h = PH; *dirty = 0;
  if (!g_open) return NULL;
  if (g_dirty) { render(); g_dirty = 0; *dirty = 1; }
  return g_px;
}
