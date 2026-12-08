// OpenGL ES 1.1 (iOS) -> vitaGL bridge.
// The game's "screen" framebuffer (the one EAGL attaches to the layer) is redirected to vitaGL's
// framebuffer 0, and viewport/scissor are scaled to centre the game image on 960x544.
#include <vitaGL.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <math.h>
#include <stdio.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include "ds.h"
#include "gfx.h"

static int g_gl_ready;
struct VP { GLint sz; GLenum ty; GLsizei st; const void *p; }; static struct VP g_vp_[3];   // the game's vertex, color, texcoord
static GLuint g_fbB;   // FBO where the game composes the 480x320 screen
static float g_pf_x0 = 27, g_pf_x1 = 453;
static float g_skip_r[4], g_skip_dx; static unsigned g_skip_frame, g_frame_no = 100;
// tap on the moved SKIP button -> original button position (480x320 game coordinates)
// ---- CPU at 444 MHz only while loading ----
// Stage loads spend 0.5–0.8 s per texture in the game's own loader (measured).
// 444 MHz is an official Vita clock speed (no plugins). It is raised when the main thread stops producing
// frames (>60 ms) or when a large texture is uploaded, and goes back to the base speed 0.5 s later.
// If the base speed is already >=444 (user overclock), nothing is changed.
#include <psp2/power.h>
static volatile uint64_t g_boost_until; static int g_cpu_play;
static volatile int g_clock_reapply;   // set after the Vita wakes up: the clock thread sets the speed again
void gfx_clock_reapply(void) { g_clock_reapply = 1; }
void gfx_boost_hint(void) { g_boost_until = sceKernelGetProcessTimeWide() + 500000; }
static int clock_thread(SceSize n, void *p) {
  int base = scePowerGetArmClockFrequency();
  dslog("CPU clock at start: %d MHz%s", base, base >= 444 ? " (>=444: load boost disabled)" : "");
  if (base >= 444) return sceKernelExitDeleteThread(0);
  unsigned last = g_frame_no; uint64_t last_t = sceKernelGetProcessTimeWide(), b0 = 0; int boosted = 0;
  for (;;) {
    sceKernelDelayThread(20000);
    uint64_t now = sceKernelGetProcessTimeWide();
    if (g_frame_no != last) { last = g_frame_no; last_t = now; }
    else if (now - last_t > 60000 && now - last_t < 6000000) g_boost_until = now + 500000;   // main thread stalled (loading)
    // Build 22: also 444 MHz during gameplay (as Futari). Build 21 at 333 MHz: drawing 11-12 ms in busy scenes
    // (45-48 FPS windows that were not the game's own slowdown).
    // build 23: for the whole run (deaths, stage results, pause included). Build 22 used "player updating", which
    // dropped to 333 MHz for ~1 s at every death.
    extern int pad_run_active(void);
    int play = pad_run_active();
    if (play != g_cpu_play) { g_cpu_play = play; dslog("CPU: %d MHz (%s)", play ? 444 : base, play ? "run" : "menus"); }
    int want = now < g_boost_until || play;
    if (g_clock_reapply) { g_clock_reapply = 0; boosted = !want; }   // (build 25: after sleep)
    if (want != boosted) {
      int r = scePowerSetArmClockFrequency(want ? 444 : base); boosted = want;
      if (want) b0 = now;
      else if (!g_cpu_play) dslogv("[CPU-bound] load boost: CPU at 444 MHz for %.0f ms, back to %d MHz (%08x) [CPU-bound: game decompressor on the loader thread]",
                 (now - b0) / 1000.0, base, r);
    }
  }
  return 0;
}
void gfx_boost_start(void) {
  SceUID t = sceKernelCreateThread("mh_clock", clock_thread, 0x10000100 - 0x20, 0x4000, 0, 0x40000 /* core 2 */, NULL);
  if (t >= 0) sceKernelStartThread(t, 0, NULL);
}
void gfx_skip_remap(float *x, float *y) {
  if (g_frame_no - g_skip_frame > 10) return;
  if (*x >= g_skip_r[0] - 6 && *x <= g_skip_r[2] + 6 && *y >= g_skip_r[1] - 6 && *y <= g_skip_r[3] + 6) *x += g_skip_dx;
}   // playfield inside the 480x320 composed screen
#define TEXNAMES 512
static char g_tex_file[TEXNAMES][16]; static uint16_t g_tex_w[TEXNAMES], g_tex_h[TEXNAMES];   // texture -> source data*.bin
static int g_draw_dump_quads;
extern int ui_touch_mode(void);
static int ui_touch_mode_c(void) { return ui_touch_mode(); }
int g_draw_dump;   // diagnostics: 2 = requested, 1 = dumping this frame
static GLenum g_mm = GL_MODELVIEW; static float g_col[4] = {1, 1, 1, 1}; static GLenum g_bs = GL_ONE, g_bd = GL_ZERO;
int g_gfx_active;
static void apply_vp_sc(void);
#include "tstate.h"
static TState *vpts(void) {
  TState *t = ts_get();
  if (!t->vp_init) { t->vp_init = 1; t->vp[2] = t->sc[2] = 320; t->vp[3] = t->sc[3] = 480; }
  return t;
}
#define g_vp (vpts()->vp)
#define g_sc (vpts()->sc)

#include <psp2/kernel/threadmgr.h>
#include "tstate.h"
// vitaGL is not thread-safe: all the game's GL calls go through a recursive mutex.
// On iOS each game thread uses its own EAGLContext; we emulate the minimum of that state
// (bound texture and framebuffer) and restore it when the thread using GL changes.
static SceKernelLwMutexWork g_glmx; static int g_glmx_ok; static SceUID g_gl_owner;
static void gl_bind_fb_raw(GLuint fb);
static uint64_t g_main_wait, g_main_wait_max;   // µs the main thread waited for the GL lock
void gfx_lock_report(void) {
  if (g_main_wait > 50000)
    dslogv("[CPU-bound] main thread waited %.0f ms for the GL lock in 5 s (longest %.0f ms) [CPU-bound: texture uploads on the loader thread block the main thread]",
          g_main_wait / 1000.0, g_main_wait_max / 1000.0);
  g_main_wait = g_main_wait_max = 0;
}
static void gl_enter(void) {
  if (!g_glmx_ok) { sceKernelCreateLwMutex(&g_glmx, "gl", 2, 0, NULL); g_glmx_ok = 1; }
  // Measures how long the main thread waits for the GL lock (texture uploads on another thread).
  extern int threads_is_main(void);
  if (threads_is_main() && sceKernelTryLockLwMutex(&g_glmx, 1) < 0) {
    uint64_t t0 = sceKernelGetProcessTimeWide();
    sceKernelLockLwMutex(&g_glmx, 1, NULL);
    uint64_t w = sceKernelGetProcessTimeWide() - t0; g_main_wait += w; if (w > g_main_wait_max) g_main_wait_max = w;
  } else if (!threads_is_main()) sceKernelLockLwMutex(&g_glmx, 1, NULL);
  SceUID me = sceKernelGetThreadId();
  if (me != g_gl_owner) {
    TState *t = ts_get();
    if (g_gl_owner) { glBindTexture(GL_TEXTURE_2D, t->tex); gl_bind_fb_raw(t->fb); }
    g_gl_owner = me;
  }
}
static void gl_leave(void) { sceKernelUnlockLwMutex(&g_glmx, 1); }
static GLuint g_cur_fb, g_cur_rb;
static GLuint g_screen_rb;               // renderbuffer attached to the screen
static int g_game_w = 320, g_game_h = 480;
static float g_sx = 544.0f / 480, g_sy = 544.0f / 480; static int g_ox = 299, g_oy;
#define MAXFB 64
static struct { GLuint fb, color_rb, color_tex; } g_fbs[MAXFB];
#define MAXRB 64
static struct { GLuint id; int w, h; } g_rbs[MAXRB];
static GLuint g_next_rb = 0x1000;

static GLboolean splash_none(const vglSplashDetails *d);
// ---- the game's "screen" is an offscreen 320x480 target ----
// The game draws its screen at native resolution (as on the iPhone) and the frame is scaled once to the Vita
// screen in gfx_present. Before (build 2) the game's viewport was scaled straight onto the 960x544 screen:
// geometry outside the viewport stayed visible on the sides (GXM does not clip to the viewport), menu fades did
// not cover those strips, and tiled pictures showed seams from filtering at a 1.13x scale.
static GLuint g_main_fbo, g_main_tex; static int g_main_w, g_main_h;
// Gameplay zoom: visible game rows (480 = whole screen; 426 = everything above the decorative strip at the bottom,
// measured on build 7 screenshots: the ornament starts at Vita line 483 of 544 = game row 426; the Bomb icon row stays)
#define ZOOM_ROWS 426
static int g_vis_h = 480;
int gfx_visible_h(void) { return g_vis_h; }
static void layout_for(int vis_h) {   // scale and position of the game image on the Vita screen
  float s = 960.0f / g_game_w; if (544.0f / vis_h < s) s = 544.0f / vis_h;
  g_sx = g_sy = s; g_ox = (int)((960 - g_game_w * s) / 2); g_oy = (int)((544 - vis_h * s) / 2);
  // Zoom: 320 x 544/426 = 408.6 px wide, not a whole number (sides of 275 and 276.4 px). The width is rounded to
  // 408 px (x 1.275 horizontally, x 1.277 vertically: 0.16 %, not visible) so the game covers x 276-683 exactly and
  // each bezel side is 276 px.
  if (vis_h < g_game_h && g_game_w == 320) { g_sx = 408.0f / 320.0f; g_ox = 276; }
  // Without zoom (menus): 320 x 544/480 = 362.7 px; rounded to 362 (x 1.131 / x 1.133) -> x 299-660, sides of 299 px.
  else if (g_game_w == 320 && vis_h == 480) { g_sx = 362.0f / 320.0f; g_ox = 299; }
  g_vis_h = vis_h;
}
// ---- orientation: 0 YOKO (landscape), 1 TATE 1 (Vita turned right, d-pad up), 2 TATE 2 (turned left) ----
// In TATE the whole game screen (320x480, bottom strip and touch icons included) is shown at x1.7 = 544x816,
// centred on the 960-line long side: portrait rows 72-887, with 72-line bands above and below (bezel_vertical.png).
// "Portrait" coordinates: x 0-543 left to right, y 0-959 top to bottom, as the player holds the Vita.
static int g_orient;
int gfx_orient(void) { return g_orient; }
#define TATE_S 1.7f
#define TATE_Y0 72.0f
static void portrait_to_screen(float px, float py, float *X, float *Y) {
  if (g_orient == 1) { *X = py; *Y = 544 - px; }          // turned right: portrait top = screen left
  else { *X = 960 - py; *Y = px; }                        // turned left: portrait top = screen right
}
static void map_pt(float gx, float gy, float *X, float *Y) {   // game point -> Vita screen
  if (!g_orient) { *X = g_ox + gx * g_sx; *Y = g_oy + gy * g_sy; return; }
  portrait_to_screen(gx * TATE_S, TATE_Y0 + gy * TATE_S, X, Y);
}
void gfx_screen_to_game(float X, float Y, float *gx, float *gy) {   // Vita screen (960x544) -> game point
  if (!g_orient) { *gx = (X - g_ox) / g_sx; *gy = (Y - g_oy) / g_sy; return; }
  float px, py;
  if (g_orient == 1) { px = 544 - Y; py = X; } else { px = Y; py = 960 - X; }
  *gx = px / TATE_S; *gy = (py - TATE_Y0) / TATE_S;
}
static void map_rect(float gx0, float gy0, float gx1, float gy1, float v[8]) {   // strip order TL, TR, BL, BR
  map_pt(gx0, gy0, &v[0], &v[1]); map_pt(gx1, gy0, &v[2], &v[3]); map_pt(gx0, gy1, &v[4], &v[5]); map_pt(gx1, gy1, &v[6], &v[7]);
}
void gfx_set_orient(int o) { g_orient = o; }
static float g_cc[4];   // the game's glClearColor (restored after presenting)
static GLuint main_fbo(void) {
  if (g_main_fbo && g_main_w == g_game_w && g_main_h == g_game_h) return g_main_fbo;
  if (!g_main_tex) glGenTextures(1, &g_main_tex);
  if (!g_main_fbo) glGenFramebuffers(1, &g_main_fbo);
  glBindTexture(GL_TEXTURE_2D, g_main_tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, g_game_w, g_game_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glBindFramebuffer(GL_FRAMEBUFFER, g_main_fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_main_tex, 0);
  glBindTexture(GL_TEXTURE_2D, ts_get()->tex);
  g_main_w = g_game_w; g_main_h = g_game_h;
  dslog("[VMEM-bound] game screen rendered offscreen at %dx%d (%d KiB of VRAM), scaled x%.3f to the Vita screen",
        g_main_w, g_main_h, g_main_w * g_main_h * 4 / 1024, g_sx);
  return g_main_fbo;
}
void gfx_init(void) {
  if (g_gl_ready) return;
  // The "#c76f…" number at the bottom left was the vitaGL commit (c76f75e) that its splash screen
  // draws next to the spinning logo. It is painted black on the logo's black background.
  vglSetCustomSplashscreenHashColor(0.0f, 0.0f, 0.0f, 0.0f);
  // No spinning vitaGL logo; a black screen while loading. vitaGL's own splash screen API is used
  // with empty callbacks: init does not load the logo's 3D model and main only clears the screen
  // to black and reports it is done, so it ends as soon as the game draws its first frame.
  vglSetupCustomSplashscreen(splash_none, NULL, splash_none, GL_TRUE);
  vglInitExtended(0, 960, 544, 0x1000000, SCE_GXM_MULTISAMPLE_NONE);
  g_gl_ready = 1; g_gfx_active = 1;
  { void gfx_boost_start(void); gfx_boost_start(); }
  SceKernelFreeMemorySizeInfo mi = {sizeof(mi)};
  sceKernelGetFreeMemorySize(&mi);
  dslog("[GPU-bound] vitaGL started 960x544. Free: RAM %u MiB, CDRAM(VMEM) %u MiB, phycont %u MiB",
        mi.size_user >> 20, mi.size_cdram >> 20, mi.size_phycont >> 20);
}
// The screen framebuffer is the one whose colour attachment is a renderbuffer (the EAGL layer's).
// Bug Princess binds it and even draws a test quad into it BEFORE renderbufferStorage:fromDrawable: gives the
// renderbuffer its storage; before this check it went to vitaGL as an FBO without colour -> crash in scene_reset.
static int fb_is_screen(GLuint fb) {
  if (fb == 0) return 1;
  for (int i = 0; i < MAXFB; i++) if (g_fbs[i].fb == fb)
    return g_fbs[i].color_rb && (!g_screen_rb || g_fbs[i].color_rb == g_screen_rb);
  return 0;
}
// An FBO with nothing to draw into (no colour texture, not the screen): iOS drops those draws; so do we.
static int fb_drawable(GLuint fb) {
  if (fb_is_screen(fb)) return 1;
  for (int i = 0; i < MAXFB; i++) if (g_fbs[i].fb == fb) return g_fbs[i].color_tex != 0;
  return 0;
}
static int fb_skip(const char *what) {
  if (fb_drawable(g_cur_fb)) return 0;
  static int n; if (n++ < 5) dslog("[GPU-bound] [warning] %s on framebuffer %u without colour attachment: skipped (as on iOS)", what, g_cur_fb);
  return 1;
}
static int screen_bound(void) { return fb_is_screen(g_cur_fb); }

void gfx_set_screen(int w, int h) {
  int changed = g_screen_rb != g_cur_rb || g_game_w != w || g_game_h != h;
  g_screen_rb = g_cur_rb; g_game_w = w; g_game_h = h;
  layout_for(h); float s = g_sx;
  for (int i = 0; i < MAXRB; i++) if (g_rbs[i].id == g_cur_rb) { g_rbs[i].w = w; g_rbs[i].h = h; }
  if (changed) dslogv("[GPU-bound] game screen %dx%d -> %dx%d at (%d,%d) scale x1000=%d", w, h, (int)(w * s), (int)(h * s), g_ox, g_oy, (int)(s * 1000));
  if (screen_bound()) gl_bind_fb_raw(g_cur_fb);
}
float gfx_scale(void) { return g_sx; }
float gfx_scale_y(void) { return g_sy; }
int gfx_ox(void) { return g_ox; }
int gfx_oy(void) { return g_oy; }
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#include <psp2/io/fcntl.h>
#include "font.h"
#include <psp2/io/stat.h>
static void shot_write(void *ctx, void *data, int size) { sceIoWrite(*(SceUID *)ctx, data, size); }
static void take_screenshot(void) {
  static int n;
  uint8_t *px = malloc(960 * 544 * 4);
  if (!px) return;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glReadPixels(0, 0, 960, 544, GL_RGBA, GL_UNSIGNED_BYTE, px);
  for (int y = 0; y < 272; y++) for (int x = 0; x < 960 * 4; x++) { uint8_t t = px[y * 3840 + x]; px[y * 3840 + x] = px[(543 - y) * 3840 + x]; px[(543 - y) * 3840 + x] = t; }
  for (int i = 0; i < 960 * 544; i++) px[i * 4 + 3] = 255;
  char path[96]; sceIoMkdir(GAME_DIR "/shots", 0777);
  snprintf(path, sizeof path, GAME_DIR "/shots/shot_%03d.png", n++);
  SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) { stbi_write_png_to_func(shot_write, &fd, 960, 544, 4, px, 960 * 4); sceIoClose(fd); dslog("captura guardada: %s", path); }
  free(px);
  gl_bind_fb_raw(g_cur_fb);
}
// ---- composition of UIKit views (text, windows) on top of the game frame ----
void gfx_upload_view(uint32_t *tex, const uint8_t *rgba, int w, int h) {
  if (!*tex) glGenTextures(1, tex);
  glBindTexture(GL_TEXTURE_2D, *tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
static int g_composing;
static void compose_begin(void) {
  if (!g_composing) {
    g_composing = 1;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, 960, 544); glDisable(GL_ALPHA_TEST);
    // clip to the visible game area: text/cursor must not spill into the side strips
    int sx0 = g_ox < 0 ? 0 : g_ox, sy0 = g_oy < 0 ? 0 : g_oy;
    int sx1 = g_ox + (int)(g_game_w * g_sx), sy1 = g_oy + (int)(g_vis_h * g_sy);
    if (g_orient) { float v[8]; map_rect(0, 0, g_game_w, g_vis_h, v);
      float a = v[0], b = v[0], c = v[1], d = v[1];
      for (int i = 0; i < 8; i += 2) { if (v[i] < a) a = v[i]; if (v[i] > b) b = v[i]; if (v[i+1] < c) c = v[i+1]; if (v[i+1] > d) d = v[i+1]; }
      sx0 = (int)a; sx1 = (int)(b + 0.5f); sy0 = (int)c; sy1 = (int)(d + 0.5f); }
    if (g_game_w <= 0) { sx1 = 960; sy1 = 544; }
    if (sx1 > 960) sx1 = 960; if (sy1 > 544) sy1 = 544;
    glEnable(GL_SCISSOR_TEST); glScissor(sx0, 544 - sy1, sx1 - sx0, sy1 - sy0);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrthof(0, 960, 544, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY); glEnableClientState(GL_TEXTURE_COORD_ARRAY); glDisableClientState(GL_COLOR_ARRAY);
  }
}
void gfx_draw_view_tex(uint32_t tex, int w, int h, float x, float y, float alpha) {
  compose_begin();
  float v[8], t[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  map_rect(x, y, x + w, y + h, v);   // (also rotated in TATE)
  glBindTexture(GL_TEXTURE_2D, tex); glColor4f(1, 1, 1, alpha);
  glVertexPointer(2, GL_FLOAT, 0, v); glTexCoordPointer(2, GL_FLOAT, 0, t);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
static void compose_end(GLboolean blend, GLboolean tex2d, GLboolean scis, GLboolean alpha, GLboolean va, GLboolean ca, GLboolean ta) {
  if (!g_composing) return;
  g_composing = 0;
  glMatrixMode(GL_PROJECTION); glPopMatrix(); glMatrixMode(GL_MODELVIEW); glPopMatrix(); glMatrixMode(g_mm);
  if (!blend) glDisable(GL_BLEND); glBlendFunc(g_bs, g_bd);
  if (!tex2d) glDisable(GL_TEXTURE_2D); if (!scis) glDisable(GL_SCISSOR_TEST); if (alpha) glEnable(GL_ALPHA_TEST);
  if (!va) glDisableClientState(GL_VERTEX_ARRAY); if (!ta) glDisableClientState(GL_TEXTURE_COORD_ARRAY); if (ca) glEnableClientState(GL_COLOR_ARRAY);
  if (g_vp_[0].p) glVertexPointer(g_vp_[0].sz, g_vp_[0].ty, g_vp_[0].st, g_vp_[0].p);
  if (g_vp_[1].p) glColorPointer(g_vp_[1].sz, g_vp_[1].ty, g_vp_[1].st, g_vp_[1].p);
  if (g_vp_[2].p) glTexCoordPointer(g_vp_[2].sz, g_vp_[2].ty, g_vp_[2].st, g_vp_[2].p);
  glColor4f(g_col[0], g_col[1], g_col[2], g_col[3]);
  glBindTexture(GL_TEXTURE_2D, ts_get()->tex);
  gl_bind_fb_raw(g_cur_fb);
}
void ui_compose(void);
// ---- Bezel: 960x544 PNG images. During gameplay the game's own frame is removed
// (see w_glDrawArrays) and the two side strips of the image (118 px each) are drawn beside
// the playfield (x 118–842). The centre of the image is not used.
#define BEZEL_W 118
extern unsigned char *stbi_load_from_memory(const unsigned char *b, int len, int *x, int *y, int *comp, int req);
// If the image is not in ux0:data/deathsmiles/, the copy included in the VPK (app0:bezels/) is used.
// So the bezels come with the installation and can be replaced by placing a PNG in ux0:data/deathsmiles/.
static GLboolean splash_none(const vglSplashDetails *d) { (void)d; return GL_TRUE; }
static unsigned char *load_png(const char *path, int *w, int *h) {
  SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (fd < 0 && !strncmp(path, GAME_DIR "/", sizeof(GAME_DIR))) {
    char alt[160]; snprintf(alt, sizeof alt, "app0:bezels/%s", path + sizeof(GAME_DIR)); fd = sceIoOpen(alt, SCE_O_RDONLY, 0);
    if (fd >= 0) dslogv("bezel: using the VPK copy %s", alt);
  }
  if (fd < 0) return NULL;
  int n = sceIoLseek(fd, 0, SCE_SEEK_END); sceIoLseek(fd, 0, SCE_SEEK_SET);
  unsigned char *buf = malloc(n); sceIoRead(fd, buf, n); sceIoClose(fd);
  int ch; unsigned char *px = stbi_load_from_memory(buf, n, w, h, &ch, 4); free(buf); return px;
}
extern void stbi_image_free(void *p);
static GLuint g_bezel_tex; static int g_bezel_state, g_bezel_w, g_bezel_h;   // state: 0 not tried, 1 loaded, -1 missing
static int g_cursor_vis;   // menu cursor visible (pause, Continue): do not hide small pieces (Yes/No, Resume…)
static int g_play_frame;   // in this frame the game composed the gameplay screen
static int g_since_play = 1000;   // frames since the last gameplay screen
int gfx_in_gameplay(void) { return g_since_play < 30; }   // gameplay (includes pause and Continue, which draw the game behind them)
// Per-character bezel: the game stores the current character in a global integer (game 0x3439dc, written at
// game+0x61eb2 next to the "*** CharaNo : %d" log). Order of the names in the executable: WINDIA, CASPER,
// FOLLETT, ROSA (0..3). Files: bezel_<name>.png;
// if missing, bezel.png. The textures are kept (up to 5 × ~2 MiB of VRAM).
extern uintptr_t g_base; extern uint32_t g_vmbase;
// 4 = unused slot; 5 = Tiara (Smartphone mode)
static const char *g_chara_names[6] = {"windia", "casper", "follett", "rosa", "personaje4", "tiara"};
#define NCHARA 6
static GLuint g_btex[NCHARA + 1]; static int g_bstate[NCHARA + 1];   // 0 not tried, 1 loaded, -1 missing; last = bezel.png
static int g_cur_chara = -2;
static GLuint bezel_tex_for(int k) {
  if (!g_bstate[k]) {
    char path[96];
    if (k < NCHARA) snprintf(path, sizeof path, GAME_DIR "/bezel_%s.png", g_chara_names[k]);
    else snprintf(path, sizeof path, GAME_DIR "/bezel.png");
    int w, h; unsigned char *px = load_png(path, &w, &h);
    if (!px) { g_bstate[k] = -1; dslogv("bezel: %s not found", path); }
    else {
      glGenTextures(1, &g_btex[k]); glBindTexture(GL_TEXTURE_2D, g_btex[k]);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
      free(px); g_bstate[k] = 1;
      dslogv("[VMEM-bound] bezel loaded: %s %dx%d (%d KiB of VRAM)", path, w, h, w * h * 4 / 1024);
    }
  }
  return g_bstate[k] == 1 ? g_btex[k] : 0;
}
static void bezel_load(void) {   // picks the bezel for the current character (checked on every gameplay frame)
  int c = *(volatile int32_t *)(g_base + 0x3439dc - g_vmbase);
  if (c == g_cur_chara && g_bezel_state) return;
  g_cur_chara = c;
  GLuint t = (c >= 0 && c < NCHARA) ? bezel_tex_for(c) : 0;
  if (!t) t = bezel_tex_for(NCHARA);
  g_bezel_tex = t; g_bezel_state = t ? 1 : -1;
  dslogv("bezel: personaje %d (%s) -> %s", c, (c >= 0 && c < NCHARA) ? g_chara_names[c] : "?", t ? "character bezel" : "game's own frame");
}
// Outside gameplay the game only draws its central rectangle and never clears the sides of the screen:
// without this the last bezel image stayed "stuck" in menus and loading screens. The side strips are painted black.
static int g_sides_clean;
static void sides_clear(void) {
  if (g_sides_clean >= 3) return;   // 3 frames are enough (vitaGL uses up to 3 screen buffers)
  g_sides_clean++;
  int xl = g_ox > 0 ? g_ox : 0, xr = g_ox + (int)(g_game_w * g_sx); if (xr > 960) xr = 960;
  compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
  glDisableClientState(GL_TEXTURE_COORD_ARRAY); glColor4f(0, 0, 0, 1);
  float vL[8] = {0, 0, xl, 0, 0, 544, xl, 544}, vR[8] = {xr, 0, 960, 0, xr, 544, 960, 544};
  if (xl > 0) { glVertexPointer(2, GL_FLOAT, 0, vL); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  if (xr < 960) { glVertexPointer(2, GL_FLOAT, 0, vR); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glEnableClientState(GL_TEXTURE_COORD_ARRAY); glEnable(GL_TEXTURE_2D); glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
}
// Menu bezel (bezel_menu.png, 960x544): outside gameplay the game uses x 72–888, leaving 72 px per side.
static GLuint g_menu_tex; static int g_menu_state;
static void menu_bezel_draw(void) {
  if (!g_menu_state) {
    int w, h; unsigned char *px = load_png(GAME_DIR "/bezel_menu.png", &w, &h);
    if (!px) { g_menu_state = -1; dslogv("bezel: ux0:data/deathsmiles/bezel_menu.png not found (menus with black strips)"); }
    else {
      glGenTextures(1, &g_menu_tex); glBindTexture(GL_TEXTURE_2D, g_menu_tex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px); free(px); g_menu_state = 1;
      dslogv("[VMEM-bound] menu bezel loaded: %dx%d (%d KiB of VRAM)", w, h, w * h * 4 / 1024);
    }
  }
  int xl = g_ox > 0 ? g_ox : 0, xr = g_ox + (int)(g_game_w * g_sx); if (xr > 960) xr = 960;
  if (g_menu_state != 1) { if (g_bezel_state == 1) sides_clear(); return; }
  compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
  glBindTexture(GL_TEXTURE_2D, g_menu_tex); glColor4f(1, 1, 1, 1);
  float uL = xl / 960.0f, uR = xr / 960.0f;
  float vL[8] = {0, 0, xl, 0, 0, 544, xl, 544}, tL[8] = {0, 0, uL, 0, 0, 1, uL, 1};
  float vR[8] = {xr, 0, 960, 0, xr, 544, 960, 544}, tR[8] = {uR, 0, 1, 0, uR, 1, 1, 1};
  if (xl > 0) { glVertexPointer(2, GL_FLOAT, 0, vL); glTexCoordPointer(2, GL_FLOAT, 0, tL); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  if (xr < 960) { glVertexPointer(2, GL_FLOAT, 0, vR); glTexCoordPointer(2, GL_FLOAT, 0, tR); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4); }
  glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
}
static void bezel_draw(void) {
  extern int ui_talk_active(void);
  static int talk_was;
  int talk = g_play_frame && ui_talk_active();
  if (talk != talk_was) { talk_was = talk; dslogv("bezel: %s", talk ? "dialogue scene -> menu bezel + original frame" : "back to character bezel"); }
  if (talk) { menu_bezel_draw(); return; }
  if (!g_play_frame) { g_sides_clean = (g_menu_state == 1) ? g_sides_clean : g_sides_clean; menu_bezel_draw(); return; }
  if (g_bezel_state != 1 || !g_play_frame) return;
  g_sides_clean = 0;
  compose_begin(); glDisable(GL_SCISSOR_TEST);
  float uL = (float)BEZEL_W / 960.0f, uR = (960.0f - BEZEL_W) / 960.0f;   // proportional: works even if the image is not 960 wide
  float vL[8] = {0, 0, BEZEL_W, 0, 0, 544, BEZEL_W, 544}, tL[8] = {0, 0, uL, 0, 0, 1, uL, 1};
  float vR[8] = {960 - BEZEL_W, 0, 960, 0, 960 - BEZEL_W, 544, 960, 544}, tR[8] = {uR, 0, 1, 0, uR, 1, 1, 1};
  glBindTexture(GL_TEXTURE_2D, g_bezel_tex); glColor4f(1, 1, 1, 1); glDisable(GL_BLEND);
  glVertexPointer(2, GL_FLOAT, 0, vL); glTexCoordPointer(2, GL_FLOAT, 0, tL); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glVertexPointer(2, GL_FLOAT, 0, vR); glTexCoordPointer(2, GL_FLOAT, 0, tR); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
}
// ---- Bug Princess bezels ----
// ux0:data/mushihimesama/bezel1.png ... bezel9.png (960x544). Shown exactly while the gameplay zoom is on: the
// game covers x 276-683 (408 px wide), the image's left 276 px and right 276 px are drawn beside it.
// SELECT + R: next bezel, then "no bezel"; the choice is kept in bezel.txt. Only the bezel in use is in VRAM (2 MiB).
#define BZ_MAX 9
static int g_bz_sel = -1, g_bz_loaded = -1; static GLuint g_bz_tex; static int g_bz_have[BZ_MAX + 1], g_bz_scanned;
static void bz_path(int k, char *b, int n) { snprintf(b, n, GAME_DIR "/bezel%d.png", k); }
static void bz_scan(void) {
  if (g_bz_scanned) return; g_bz_scanned = 1;
  int n = 0;
  for (int k = 1; k <= BZ_MAX; k++) {
    char p[96], alt[96]; bz_path(k, p, sizeof p); snprintf(alt, sizeof alt, "app0:bezels/bezel%d.png", k);
    SceIoStat st; g_bz_have[k] = sceIoGetstat(p, &st) >= 0 || sceIoGetstat(alt, &st) >= 0; n += g_bz_have[k];
  }
  char b[8] = {0}; SceUID fd = sceIoOpen(GAME_DIR "/bezel.txt", SCE_O_RDONLY, 0);
  int saved = -1; if (fd >= 0) { sceIoRead(fd, b, 7); sceIoClose(fd); saved = atoi(b); }
  if (saved == 0) g_bz_sel = 0;
  else if (saved > 0 && saved <= BZ_MAX && g_bz_have[saved]) g_bz_sel = saved;
  else { g_bz_sel = 0; for (int k = 1; k <= BZ_MAX; k++) if (g_bz_have[k]) { g_bz_sel = k; break; } }
  dslog("bezels: %d found (bezel1-9.png), using %d", n, g_bz_sel);
}
static volatile int g_bz_next_req;
void gfx_bezel_next(void) { g_bz_next_req = 1; }   // input thread -> applied in compose (GL thread)
static void bz_apply_next(void) {
  bz_scan();
  int k = g_bz_sel;
  do { k = (k + 1) % (BZ_MAX + 1); } while (k != 0 && !g_bz_have[k]);
  g_bz_sel = k;
  SceUID fd = sceIoOpen(GAME_DIR "/bezel.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) { char b[8]; int n = snprintf(b, sizeof b, "%d\n", k); sceIoWrite(fd, b, n); sceIoClose(fd); }
  char t[48]; if (k) snprintf(t, sizeof t, "Wallpaper %d", k); else snprintf(t, sizeof t, "Wallpaper OFF");
  void gfx_toast(const char *); gfx_toast(t);
  dslog("bezel: %d", k);
}
static GLuint bz_make_tex(int w, int h, const unsigned char *px) {
  GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
  return t;
}
// background decoding: job 0 = none, 1 = decoding, 2 = decoded (uploading), 3 = failed
static volatile int g_bz_job; static int g_bz_job_sel, g_bz_job_w, g_bz_job_h, g_bz_job_row; static unsigned char *volatile g_bz_job_px;
static GLuint g_bz_new_tex; static uint64_t g_bz_job_t0;
static int bz_decode_thread(SceSize n, void *a) {
  char p[96]; bz_path(g_bz_job_sel, p, sizeof p);
  int w = 0, h = 0; unsigned char *px = load_png(p, &w, &h);
  g_bz_job_w = w; g_bz_job_h = h; g_bz_job_px = px; g_bz_job = px ? 2 : 3;
  return sceKernelExitDeleteThread(0);
}
static void bz_start_job(int sel) {
  g_bz_job_sel = sel; g_bz_job_row = 0; g_bz_job = 1; g_bz_job_t0 = sceKernelGetProcessTimeWide();
  // core 1, lower priority than the game's threads: the decoding never takes time from the main thread (core 0)
  // (build 14: priority 0x10000130 = 208 is outside the user range 64-191 -> 0x80028023, no thread, no wallpaper)
  SceUID t = sceKernelCreateThread("mh_bezel", bz_decode_thread, 0x10000100 + 0x10, 0x40000, 0, 0x20000, NULL);
  if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) { g_bz_job = 0; g_bz_loaded = sel; dslog("[CPU-bound] [error] bezel: decoding thread not started (%08x)", t); }
}
static void bz_upload_step(void) {   // one strip per frame (68 lines = 255 KiB)
  int w = g_bz_job_w, h = g_bz_job_h;
  if (g_bz_job_row == 0) {
    glGenTextures(1, &g_bz_new_tex); glBindTexture(GL_TEXTURE_2D, g_bz_new_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  }
  int rows = h - g_bz_job_row < 68 ? h - g_bz_job_row : 68;
  glBindTexture(GL_TEXTURE_2D, g_bz_new_tex);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, g_bz_job_row, w, rows, GL_RGBA, GL_UNSIGNED_BYTE, g_bz_job_px + (size_t)g_bz_job_row * w * 4);
  g_bz_job_row += rows;
  if (g_bz_job_row >= h) {
    if (g_bz_tex) glDeleteTextures(1, &g_bz_tex);
    g_bz_tex = g_bz_new_tex; g_bz_new_tex = 0; free(g_bz_job_px); g_bz_job_px = NULL;
    g_bz_loaded = g_bz_job_sel; g_bz_job = 0;
    dslog("[OK] bezel %d ready in %.0f ms, decoded on core 1 and uploaded in strips (no main-thread stall)", g_bz_loaded,
          (sceKernelGetProcessTimeWide() - g_bz_job_t0) / 1000.0);
  }
}
static void bp_bezel_draw(void) {
  bz_scan();
  if (g_bz_next_req) { g_bz_next_req = 0; bz_apply_next(); }
  // Wallpaper change: the PNG (960x544) is decoded on another core and uploaded in strips of 68 lines per frame;
  // the previous wallpaper stays until the new one is complete. (Build 13: decoded on the main thread, 0.7-2.6 s
  // stalls when changing it during play.) The first one, at start, is loaded directly.
  if (g_bz_sel != g_bz_loaded && !g_bz_job) {
    if (g_bz_sel <= 0 || g_bz_loaded < 0) {   // OFF, or the first load at start
      if (g_bz_tex) { glDeleteTextures(1, &g_bz_tex); g_bz_tex = 0; }
      g_bz_loaded = g_bz_sel;
      if (g_bz_sel > 0) {
        char p[96]; bz_path(g_bz_sel, p, sizeof p); int w, h; unsigned char *px = load_png(p, &w, &h);
        if (px) { g_bz_tex = bz_make_tex(w, h, px); free(px); dslog("[VMEM-bound] bezel %d loaded: %dx%d (%d KiB of VRAM)", g_bz_sel, w, h, w * h * 4 / 1024); }
        else dslog("[warning] bezel: %s could not be read", p);
      }
    } else bz_start_job(g_bz_sel);
  }
  if (g_bz_job == 2) bz_upload_step();
  else if (g_bz_job == 3) { g_bz_job = 0; g_bz_loaded = g_bz_job_sel; dslog("[warning] bezel %d could not be read", g_bz_job_sel); }
  // TATE: bezel_vertical.png (544x960, portrait): only its top and bottom bands (72 lines each) are drawn, in menus and
  // in play; the landscape wallpapers and the menu bezel are not used.
  if (g_orient) {
    static GLuint vt; static int vs;
    if (!vs) {
      int w, h; unsigned char *px = load_png(GAME_DIR "/bezel_vertical.png", &w, &h);
      if (!px) { vs = -1; dslog("bezel: bezel_vertical.png not found (black bands)"); }
      else { vt = bz_make_tex(w, h, px); free(px); vs = 1; dslog("[VMEM-bound] vertical bezel loaded: %dx%d (%d KiB of VRAM)", w, h, w * h * 4 / 1024); }
    }
    if (vs != 1) return;
    compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, vt); glColor4f(1, 1, 1, 1);
    float bands[2][2] = {{0, TATE_Y0}, {960 - TATE_Y0, 960}};
    for (int i = 0; i < 2; i++) {
      float y0 = bands[i][0], y1 = bands[i][1], v[8], t[8] = {0, y0 / 960, 1, y0 / 960, 0, y1 / 960, 1, y1 / 960};
      portrait_to_screen(0, y0, &v[0], &v[1]); portrait_to_screen(544, y0, &v[2], &v[3]);
      portrait_to_screen(0, y1, &v[4], &v[5]); portrait_to_screen(544, y1, &v[6], &v[7]);
      glVertexPointer(2, GL_FLOAT, 0, v); glTexCoordPointer(2, GL_FLOAT, 0, t); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
    return;
  }
  // Menus (no zoom): bezel_menu.png (960x544; the game covers x 299-660, sides of 299 px), always (the user's choice:
// fixed in menus; SELECT + R only changes the gameplay wallpaper, 1-7 and OFF).
  static GLuint menu_tex; static int menu_state;   // 0 not tried, 1 loaded, -1 missing
  if (g_vis_h >= g_game_h) {
    if (!menu_state) {
      int w, h; unsigned char *px = load_png(GAME_DIR "/bezel_menu.png", &w, &h);
      if (!px) { menu_state = -1; dslog("bezel: bezel_menu.png not found (menus with black sides)"); }
      else {
        glGenTextures(1, &menu_tex); glBindTexture(GL_TEXTURE_2D, menu_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px); free(px); menu_state = 1;
        dslog("[VMEM-bound] menu bezel loaded: %dx%d (%d KiB of VRAM)", w, h, w * h * 4 / 1024);
      }
    }
    if (menu_state != 1) return;
    float xl = g_ox, xr = g_ox + g_game_w * g_sx;
    compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, menu_tex); glColor4f(1, 1, 1, 1);
    float uL = xl / 960.0f, uR = xr / 960.0f;
    float vL[8] = {0, 0, xl, 0, 0, 544, xl, 544}, tL[8] = {0, 0, uL, 0, 0, 1, uL, 1};
    float vR[8] = {xr, 0, 960, 0, xr, 544, 960, 544}, tR[8] = {uR, 0, 1, 0, uR, 1, 1, 1};
    glVertexPointer(2, GL_FLOAT, 0, vL); glTexCoordPointer(2, GL_FLOAT, 0, tL); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glVertexPointer(2, GL_FLOAT, 0, vR); glTexCoordPointer(2, GL_FLOAT, 0, tR); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
    return;
  }
  if (!g_bz_tex) return;   // gameplay bezel: only together with the gameplay zoom
  float xl = g_ox, xr = g_ox + g_game_w * g_sx;
  compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
  glBindTexture(GL_TEXTURE_2D, g_bz_tex); glColor4f(1, 1, 1, 1);
  float uL = xl / 960.0f, uR = xr / 960.0f;
  float vL[8] = {0, 0, xl, 0, 0, 544, xl, 544}, tL[8] = {0, 0, uL, 0, 0, 1, uL, 1};
  float vR[8] = {xr, 0, 960, 0, xr, 544, 960, 544}, tR[8] = {uR, 0, 1, 0, uR, 1, 1, 1};
  glVertexPointer(2, GL_FLOAT, 0, vL); glTexCoordPointer(2, GL_FLOAT, 0, tL); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glVertexPointer(2, GL_FLOAT, 0, vR); glTexCoordPointer(2, GL_FLOAT, 0, tR); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glEnable(GL_BLEND); glEnable(GL_SCISSOR_TEST);
}
// ---- menu pointer (input.c): white arrow with a dark outline; slightly smaller while x is held ----
static void pointer_draw(void) {
  extern int input_pointer(float *, float *);
  float gx, gy; int st = input_pointer(&gx, &gy);
  if (!st || g_orient) return;
  float X = g_ox + gx * g_sx, Y = g_oy + gy * g_sy, k = st == 2 ? 0.8f : 1.0f;
  float out[6] = {X - 2 * k, Y - 3 * k, X - 2 * k, Y + 27 * k, X + 21 * k, Y + 20 * k};
  float in[6] = {X, Y, X, Y + 22 * k, X + 16 * k, Y + 17 * k};
  compose_begin(); glDisable(GL_SCISSOR_TEST); glDisable(GL_TEXTURE_2D); glDisableClientState(GL_TEXTURE_COORD_ARRAY);
  glColor4f(0.1f, 0.05f, 0.0f, 0.9f); glVertexPointer(2, GL_FLOAT, 0, out); glDrawArrays(GL_TRIANGLES, 0, 3);
  if (st == 2) glColor4f(1.0f, 0.85f, 0.3f, 1); else glColor4f(1, 1, 1, 1);
  glVertexPointer(2, GL_FLOAT, 0, in); glDrawArrays(GL_TRIANGLES, 0, 3);
  glColor4f(1, 1, 1, 1); glEnableClientState(GL_TEXTURE_COORD_ARRAY); glEnable(GL_TEXTURE_2D); glEnable(GL_SCISSOR_TEST);
}
// ---- Short on-screen notice (control type change) ----
// gfx_toast can be called from any thread: it only copies the text; the texture is built in compose_frame (main thread).
#define TOAST_W 320
#define TOAST_H 40
static char g_toast_txt[64]; static volatile int g_toast_new; static int g_toast_frames; static GLuint g_toast_tex;
void gfx_toast(const char *t) { snprintf(g_toast_txt, sizeof g_toast_txt, "%s", t); g_toast_new = 1; }
static void toast_draw(void) {
  if (g_toast_new) {
    g_toast_new = 0;
    uint8_t *px = malloc(TOAST_W * TOAST_H * 4);
    if (px) {
      for (int i = 0; i < TOAST_W * TOAST_H; i++) { px[i*4] = px[i*4+1] = px[i*4+2] = 0; px[i*4+3] = 190; }
      font_draw(px, TOAST_W, TOAST_H, TOAST_W * 4, g_toast_txt, 0, (TOAST_H - font_line_height(22)) / 2, TOAST_W, 22,
                0xFFFFFFFF, 1, TOAST_W, 1);
      if (!g_toast_tex) glGenTextures(1, &g_toast_tex);
      glBindTexture(GL_TEXTURE_2D, g_toast_tex);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TOAST_W, TOAST_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, px); free(px);
      g_toast_frames = 120;   // ~2 s a 60 FPS
    }
  }
  if (g_toast_frames <= 0) return;
  g_toast_frames--;
  float a = g_toast_frames < 30 ? g_toast_frames / 30.0f : 1.0f;
  float x0 = (960 - TOAST_W) / 2, y0 = 24;
  float v[8] = {x0, y0, x0 + TOAST_W, y0, x0, y0 + TOAST_H, x0 + TOAST_W, y0 + TOAST_H}, t[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  if (g_orient) {   // TATE: upright for the player, in the top band (portrait)
    float px0 = (544 - TOAST_W) / 2.0f, py0 = (TATE_Y0 - TOAST_H) / 2.0f;
    portrait_to_screen(px0, py0, &v[0], &v[1]); portrait_to_screen(px0 + TOAST_W, py0, &v[2], &v[3]);
    portrait_to_screen(px0, py0 + TOAST_H, &v[4], &v[5]); portrait_to_screen(px0 + TOAST_W, py0 + TOAST_H, &v[6], &v[7]);
  }
  compose_begin(); glDisable(GL_SCISSOR_TEST); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glBindTexture(GL_TEXTURE_2D, g_toast_tex); glColor4f(1, 1, 1, a);
  glVertexPointer(2, GL_FLOAT, 0, v); glTexCoordPointer(2, GL_FLOAT, 0, t); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glColor4f(1, 1, 1, 1); glEnable(GL_SCISSOR_TEST);
}
// ---- Options Menu (overlay.c draws the panel into an RGBA image; shown centred, upright in YOKO and TATE) ----
// panel scale in TATE (portrait 544 px wide): the Highscores screen (900 px) is reduced to fit, the menu is not
static float ov_tate_scale(int w, int h) { float k = fminf(530.0f / w, 940.0f / h); return k < 1 ? k : 1; }
static void overlay_draw(void) {
  extern const uint8_t *ov_pixels(int *, int *, int *);
  static GLuint tex; int w, h, dirty; const uint8_t *px = ov_pixels(&w, &h, &dirty);
  if (!px) return;
  if (!tex) { glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); dirty = 1; }
  glBindTexture(GL_TEXTURE_2D, tex);
  if (dirty) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
  float v[8], t[8] = {0, 0, 1, 0, 0, 1, 1, 1};
  if (!g_orient) { float x0 = (960 - w) / 2.0f, y0 = (544 - h) / 2.0f;
    v[0] = x0; v[1] = y0; v[2] = x0 + w; v[3] = y0; v[4] = x0; v[5] = y0 + h; v[6] = x0 + w; v[7] = y0 + h; }
  else { float k = ov_tate_scale(w, h), sw = w * k, sh = h * k, px0 = (544 - sw) / 2.0f, py0 = (960 - sh) / 2.0f;   // (Highscores: 900 px wide, scaled down)
    portrait_to_screen(px0, py0, &v[0], &v[1]); portrait_to_screen(px0 + sw, py0, &v[2], &v[3]);
    portrait_to_screen(px0, py0 + sh, &v[4], &v[5]); portrait_to_screen(px0 + sw, py0 + sh, &v[6], &v[7]); }
  compose_begin(); glDisable(GL_SCISSOR_TEST); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); glColor4f(1, 1, 1, 1);
  glVertexPointer(2, GL_FLOAT, 0, v); glTexCoordPointer(2, GL_FLOAT, 0, t); glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glEnable(GL_SCISSOR_TEST);
}
// Vita screen point -> controls panel point (for touches on the menu)
void gfx_screen_to_panel(float X, float Y, float *px, float *py) {
  int w, h; extern void ov_size(int *, int *); ov_size(&w, &h);   // panel size (overlay.c)
  if (!g_orient) { *px = X - (960 - w) / 2.0f; *py = Y - (544 - h) / 2.0f; return; }
  float qx, qy; if (g_orient == 1) { qx = 544 - Y; qy = X; } else { qx = Y; qy = 960 - X; }
  float k = ov_tate_scale(w, h);
  *px = (qx - (544 - w * k) / 2.0f) / k; *py = (qy - (960 - h * k) / 2.0f) / k;
}
static void compose_frame(void) {
  GLboolean blend = glIsEnabled(GL_BLEND), tex2d = glIsEnabled(GL_TEXTURE_2D), scis = glIsEnabled(GL_SCISSOR_TEST),
            alpha = glIsEnabled(GL_ALPHA_TEST), va = glIsEnabled(GL_VERTEX_ARRAY), ca = glIsEnabled(GL_COLOR_ARRAY),
            ta = glIsEnabled(GL_TEXTURE_COORD_ARRAY);
  uint64_t t0 = sceKernelGetProcessTimeWide();
  GLboolean depth = glIsEnabled(GL_DEPTH_TEST);
  { // game frame (offscreen 320x480) -> Vita screen, scaled once
    extern int pad_run_active(void), input_zoom_on(void);
    int want = (!g_orient && pad_run_active() && input_zoom_on() && g_game_h == 480) ? ZOOM_ROWS : g_game_h;
    if (want != g_vis_h) { layout_for(want); dslogv("zoom: %d visible rows, scale x%.3f", want, g_sx); }
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST); glViewport(0, 0, 960, 544);
    glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT); glClearColor(g_cc[0], g_cc[1], g_cc[2], g_cc[3]);
    if (g_main_tex) {
      compose_begin(); glDisable(GL_BLEND);
      float vb = 1.0f - (g_vis_h < g_game_h ? g_vis_h - 0.5f : (float)g_vis_h) / g_game_h;
      // (zoomed: the last Vita line samples game row 425 only; with the full 426 rows, bilinear filtering blended in
      //  row 426, the first row of the ornament, as a faint line at the bottom; build 9 epilogue)
      float v[8], t[8] = {0, 1, 1, 1, 0, vb, 1, vb};
      map_rect(0, 0, g_game_w, g_vis_h, v);
      glBindTexture(GL_TEXTURE_2D, g_main_tex); glColor4f(1, 1, 1, 1);
      glVertexPointer(2, GL_FLOAT, 0, v); glTexCoordPointer(2, GL_FLOAT, 0, t);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
      glEnable(GL_BLEND);
    }
  }
#if GAME_DS
  if (g_play_frame) bezel_load(); else if (!g_bezel_state) bezel_load();
  { extern int ui_cursor_visible(void); g_cursor_vis = ui_cursor_visible(); }
  bezel_draw();
#endif
#if !GAME_DS
  bp_bezel_draw();
#endif
  g_frame_no++; g_play_frame = 0; if (g_since_play < 1000) g_since_play++;
  ui_compose();
#if !GAME_DS
  pointer_draw();
#endif
  toast_draw();
#if !GAME_DS
  overlay_draw();
#endif
  compose_end(blend, tex2d, scis, alpha, va, ca, ta);
  if (depth) glEnable(GL_DEPTH_TEST);
  static uint64_t acc, n; acc += sceKernelGetProcessTimeWide() - t0;
  if (++n == 300) { void ui_render_report(void); ui_render_report(); dslogv("%s UIKit composition: %.2f ms per frame", acc / n > 2000 ? "[CPU-bound]" : "[OK]", acc / 1000.0 / n); acc = n = 0; }
}
static uint32_t g_frames, g_t0;
int input_take_shot_request(void);
uint64_t g_t_compose, g_t_swap;   // µs per 5 s, reported by uikit.c (frame time breakdown)
void gfx_present(void) {
  gl_enter();
  extern int threads_is_main(void);
  uint64_t p0 = sceKernelGetProcessTimeWide();
  if (threads_is_main()) compose_frame();
  if (input_take_shot_request()) take_screenshot();
  uint64_t p1 = sceKernelGetProcessTimeWide();
  vglSwapBuffers(GL_FALSE); gl_leave();
  uint64_t p2 = sceKernelGetProcessTimeWide();
  g_t_compose += p1 - p0; g_t_swap += p2 - p1;
  if (g_draw_dump == 1) { g_draw_dump = 0; g_draw_dump_quads = 0; dslogv("draw: end of dump"); }
  else if (g_draw_dump == 2) { g_draw_dump = 1; dslogv("draw: dumping one frame"); }
  g_frames++;
  uint32_t now = sceKernelGetProcessTimeLow();
  if (!g_t0) g_t0 = now;
  if (now - g_t0 >= 5000000) {
    float fps = g_frames * 1e6f / (now - g_t0);
    extern const char *g_frame_bound;   // tag of the latest frame-time breakdown (uikit.c)
    if (DS_VERBOSE) dslog("%s %.1f FPS (5 s average; details in the \"frame:\" lines)", fps < 58.0f ? g_frame_bound : "[OK]", fps);
    g_frames = 0; g_t0 = now;
  }
}

// ---- framebuffers / renderbuffers OES ----
static void ios_glGenFramebuffersOES(GLsizei n, GLuint *ids) { gl_enter(); glGenFramebuffers(n, ids); gl_leave(); }
static void ios_glDeleteFramebuffersOES(GLsizei n, const GLuint *ids) {
  for (int k = 0; k < n; k++) for (int i = 0; i < MAXFB; i++) if (g_fbs[i].fb == ids[k]) g_fbs[i].fb = 0;
  glDeleteFramebuffers(n, ids);
}
static void gl_bind_fb_raw(GLuint fb) { g_cur_fb = fb; glBindFramebuffer(GL_FRAMEBUFFER, fb_is_screen(fb) ? main_fbo() : fb); apply_vp_sc(); }
static void ios_glBindFramebufferOES(GLenum t, GLuint fb) { gl_enter(); ts_get()->fb = fb; gl_bind_fb_raw(fb); gl_leave(); }
static void ios_glGenRenderbuffersOES(GLsizei n, GLuint *ids) {
  for (int k = 0; k < n; k++) {
    ids[k] = g_next_rb++;
    for (int i = 0; i < MAXRB; i++) if (!g_rbs[i].id) { g_rbs[i].id = ids[k]; break; }
  }
}
static void ios_glBindRenderbufferOES(GLenum t, GLuint rb) { g_cur_rb = rb; ts_get()->rb = rb; }
static void ios_glRenderbufferStorageOES(GLenum t, GLenum fmt, GLsizei w, GLsizei h) {
  for (int i = 0; i < MAXRB; i++) if (g_rbs[i].id == g_cur_rb) { g_rbs[i].w = w; g_rbs[i].h = h; }
  dslogv("[VMEM-bound] glRenderbufferStorageOES fmt=%#x %dx%d (ignorado)", fmt, w, h);
}
static void ios_glFramebufferRenderbufferOES(GLenum t, GLenum att, GLenum rbt, GLuint rb) {
  if (att != 0x8CE0) return;   // only COLOR_ATTACHMENT0 matters
  for (int i = 0; i < MAXFB; i++) if (g_fbs[i].fb == g_cur_fb) { g_fbs[i].color_rb = rb; g_fbs[i].color_tex = 0; gl_enter(); gl_bind_fb_raw(g_cur_fb); gl_leave(); return; }
  for (int i = 0; i < MAXFB; i++) if (!g_fbs[i].fb) { g_fbs[i].fb = g_cur_fb; g_fbs[i].color_rb = rb; g_fbs[i].color_tex = 0; gl_enter(); gl_bind_fb_raw(g_cur_fb); gl_leave(); return; }
}
static GLuint g_rt_tex[8]; static int g_rt_n;   // textures used as render targets (playfield FBO "A")
static int is_rt_tex(GLuint t) { for (int i = 0; i < g_rt_n; i++) if (g_rt_tex[i] == t) return 1; return 0; }
static void ios_glFramebufferTexture2DOES(GLenum t, GLenum att, GLenum tt, GLuint tex, GLint lvl) {
  if (screen_bound()) { dslog("[error] render-to-texture on the screen framebuffer"); return; }
  if (tex && !is_rt_tex(tex) && g_rt_n < 8) g_rt_tex[g_rt_n++] = tex;
  if (att == 0x8CE0) {   // COLOR_ATTACHMENT0: remember that this FBO has a colour texture
    int done = 0;
    for (int i = 0; i < MAXFB && !done; i++) if (g_fbs[i].fb == g_cur_fb) { g_fbs[i].color_tex = tex; done = 1; }
    for (int i = 0; i < MAXFB && !done; i++) if (!g_fbs[i].fb) { g_fbs[i].fb = g_cur_fb; g_fbs[i].color_rb = 0; g_fbs[i].color_tex = tex; done = 1; }
  }
  gl_enter(); glFramebufferTexture2D(GL_FRAMEBUFFER, att, tt, tex, lvl); gl_leave();
}
static GLenum ios_glCheckFramebufferStatusOES(GLenum t) { return screen_bound() ? GL_FRAMEBUFFER_COMPLETE : glCheckFramebufferStatus(GL_FRAMEBUFFER); }
static void ios_glGetRenderbufferParameterivOES(GLenum t, GLenum p, GLint *v) {
  for (int i = 0; i < MAXRB; i++) if (g_rbs[i].id == g_cur_rb) {
    if (p == 0x8D42) { *v = g_rbs[i].w; return; }      // WIDTH
    if (p == 0x8D43) { *v = g_rbs[i].h; return; }      // HEIGHT
  }
  *v = 0;
}
static void ios_glGetIntegerv(GLenum p, GLint *v) {
  if (p == 0x8CA6) { *v = g_cur_fb; return; }           // FRAMEBUFFER_BINDING_OES
  if (p == 0x0BA2) { memcpy(v, g_vp, 16); return; }     // GL_VIEWPORT (game values)
  if (p == 0x0C10) { memcpy(v, g_sc, 16); return; }     // GL_SCISSOR_BOX
  if (p == 0x8CA7) { *v = g_cur_rb; return; }           // RENDERBUFFER_BINDING_OES
  glGetIntegerv(p, v);
}

// ---- viewport / scissor scaled when the target is the screen ----
// In GL, viewport and scissor are global state, not per framebuffer. The game sets the viewport
// BEFORE binding its intermediate FBO, so the "game" values are stored and translated
// every time the target changes (screen -> scaled and centred; FBO -> as is).
static void apply_vp_sc(void) {   // the screen is an offscreen target at the game's resolution: no scaling here
  glViewport(g_vp[0], g_vp[1], g_vp[2], g_vp[3]);
  glScissor(g_sc[0], g_sc[1], g_sc[2], g_sc[3]);
}
static void ios_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
  gl_enter(); g_vp[0] = x; g_vp[1] = y; g_vp[2] = w; g_vp[3] = h; apply_vp_sc(); gl_leave();
}
static void ios_glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
  { static int n; if (n < 30 && !(x == 0 && y == 0 && (w == 320 || w == 512 || w == 1024))) { n++;
      dslogv("diag: glScissor(%d,%d,%d,%d) on fb %u%s from game+%#x", x, y, w, h, g_cur_fb, screen_bound() ? " (screen)" : "",
            GAMEADDR(__builtin_return_address(0))); } }
  // History: the game clips its scrolling text to (0,91,320,373) = game rows 16-389, under the "HISTORY" title.
  // On the iPhone/iPad the text is never seen over the title or under the bottom bar: it shows only between the two
  // gold lines (rows ~57-407 measured on the user's iPad 4 video). The same window is used here.
  if (x == 0 && y == 91 && w == 320 && h == 373) {
    static int once; if (!once) { once = 1; dslog("History: text window rows 57-407 (as on iOS)"); }
    y = 480 - 407; h = 407 - 57;
  }
  gl_enter(); g_sc[0] = x; g_sc[1] = y; g_sc[2] = w; g_sc[3] = h; apply_vp_sc(); gl_leave();
}

// ---- functions with float: iOS convention (floats in integer registers) ----
SOFTFP static void ios_glClearColor(float r, float g, float b, float a) { gl_enter(); g_cc[0] = r; g_cc[1] = g; g_cc[2] = b; g_cc[3] = a; glClearColor(r, g, b, a); gl_leave(); }
SOFTFP static void ios_glColor4f(float r, float g, float b, float a) { gl_enter(); g_col[0] = r; g_col[1] = g; g_col[2] = b; g_col[3] = a; glColor4f(r, g, b, a); gl_leave(); }
SOFTFP static void ios_glOrthof(float l, float r, float b, float t, float n, float f) { gl_enter(); glOrthof(l, r, b, t, n, f); gl_leave(); }
SOFTFP static void ios_glTranslatef(float x, float y, float z) { gl_enter(); glTranslatef(x, y, z); gl_leave(); }
SOFTFP static void ios_glTexParameterf(GLenum t, GLenum p, float v) { gl_enter(); glTexParameterf(t, p, v); gl_leave(); }
SOFTFP static void ios_glAlphaFunc(GLenum f, float r) { gl_enter(); glAlphaFunc(f, r); gl_leave(); }

#define WV(name, params, args) static void w_##name params { gl_enter(); name args; gl_leave(); }
#define WR(ret, name, params, args) static ret w_##name params { gl_enter(); ret r = name args; gl_leave(); return r; }
static void w_glBindTexture(GLenum t, GLuint tex) { gl_enter(); if (t == GL_TEXTURE_2D) ts_get()->tex = tex; glBindTexture(t, tex); gl_leave(); }
WV(glBindBuffer, (GLenum a, GLuint b), (a, b))
static void w_glBlendFunc(GLenum a, GLenum b) { gl_enter(); g_bs = a; g_bd = b; glBlendFunc(a, b); gl_leave(); }
static void w_glClear(GLbitfield a) { gl_enter(); if (!fb_skip("glClear")) glClear(a); gl_leave(); }
static void w_glColorPointer(GLint a, GLenum b, GLsizei c, const void *d) { gl_enter(); g_vp_[1].sz = a; g_vp_[1].ty = b; g_vp_[1].st = c; g_vp_[1].p = d; glColorPointer(a, b, c, d); gl_leave(); }
static uint32_t g_tex_bytes, g_tex_count;
static void tex_log(const char *what, GLenum fmt, GLenum type, int w, int h, uint32_t bytes) {
  GLenum e = glGetError();
  g_tex_count++; g_tex_bytes += bytes;
  TState *t = ts_get();
  if (e || g_tex_count <= 400)
    dslogv("%s%s tex=%u %dx%d fmt=%#x type=%#x thread=%#x err=%#x | total %u textures, %u KiB (free VRAM %u KiB)",
          e ? "[VMEM-bound] [error] " : "", what, t->tex, w, h, fmt, type, t->tid, e, g_tex_count, g_tex_bytes >> 10,
          (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 10));
}
static void w_glCompressedTexImage2D(GLenum a, GLint b, GLenum c, GLsizei d, GLsizei e, GLint f, GLsizei g, const void *h) {
  gl_enter(); glCompressedTexImage2D(a, b, c, d, e, f, g, h); if (!b) tex_log("glCompressedTexImage2D", c, 0, d, e, g); gl_leave();
}
static void w_glDeleteTextures(GLsizei a, const GLuint *b) {
  gl_enter(); if (a > 0) dslogv("glDeleteTextures %d (first=%u) thread=%#x", a, b[0], ts_get()->tid); glDeleteTextures(a, b); gl_leave();
}
WV(glDisable, (GLenum a), (a))
WV(glDisableClientState, (GLenum a), (a))
// ---- dump of one frame's draw calls (diagnostics: SELECT+TRIANGLE, verbose builds) to locate touch buttons and frame pieces ----

static float vget(const struct VP *v, int i, int k) {
  const uint8_t *b = (const uint8_t *)v->p; int st = v->st ? v->st : v->sz * (v->ty == GL_FLOAT ? 4 : v->ty == GL_SHORT ? 2 : 1);
  const uint8_t *e = b + i * st;
  if (v->ty == GL_FLOAT) return ((const float *)e)[k];
  if (v->ty == GL_SHORT) return ((const int16_t *)e)[k];
  if (v->ty == GL_FIXED) return ((const int32_t *)e)[k] / 65536.0f;
  return ((const uint8_t *)e)[k];
}
static void w_glDrawArrays(GLenum a, GLint b, GLsizei c) {
  gl_enter();
  if (fb_skip("glDrawArrays")) { gl_leave(); return; }
  if (g_draw_dump == 1 && g_vp_[0].p) {
    float x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, u0 = 1e9, v0 = 1e9, u1 = -1e9, v1 = -1e9;
    for (int i = b; i < b + c && i < b + 4096; i++) {
      float x = vget(&g_vp_[0], i, 0), y = vget(&g_vp_[0], i, 1);
      if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y;
      if (g_vp_[2].p) { float u = vget(&g_vp_[2], i, 0), v = vget(&g_vp_[2], i, 1); if (u < u0) u0 = u; if (u > u1) u1 = u; if (v < v0) v0 = v; if (v > v1) v1 = v; }
    }
    uint32_t tx = ts_get()->tex;
    dslogv("draw: mode=%u n=%d tex=%u (%s %ux%u) fb=%u xy=(%.0f,%.0f)-(%.0f,%.0f) uv=(%.3f,%.3f)-(%.3f,%.3f)",
          a, c, tx, tx < TEXNAMES ? g_tex_file[tx] : "?", tx < TEXNAMES ? g_tex_w[tx] : 0, tx < TEXNAMES ? g_tex_h[tx] : 0,
          g_cur_fb, x0, y0, x1, y1, u0, v0, u1, v1);
    // each piece (quad) separately, to rebuild illustrations made of several pieces
    int step = a == GL_TRIANGLES ? 6 : 4;
    if ((a == GL_TRIANGLES && c % 6 == 0) || (a == GL_TRIANGLE_STRIP && c == 4)) {
      static int nq; if (g_draw_dump_quads == 0) nq = 0;
      for (int q = b; q + step <= b + c && nq < 4000; q += step, nq++) {
        float qx0 = 1e9, qy0 = 1e9, qx1 = -1e9, qy1 = -1e9, qu0 = 1e9, qv0 = 1e9, qu1 = -1e9, qv1 = -1e9;
        for (int i = q; i < q + step; i++) {
          float x = vget(&g_vp_[0], i, 0), y = vget(&g_vp_[0], i, 1);
          if (x < qx0) qx0 = x; if (x > qx1) qx1 = x; if (y < qy0) qy0 = y; if (y > qy1) qy1 = y;
          if (g_vp_[2].p) { float u = vget(&g_vp_[2], i, 0), v = vget(&g_vp_[2], i, 1); if (u < qu0) qu0 = u; if (u > qu1) qu1 = u; if (v < qv0) qv0 = v; if (v > qv1) qv1 = v; }
        }
        // orientation: u of the first and second vertex (to detect rotated or mirrored pieces)
        float ua = g_vp_[2].p ? vget(&g_vp_[2], q, 0) : 0, va = g_vp_[2].p ? vget(&g_vp_[2], q, 1) : 0;
        float xa = vget(&g_vp_[0], q, 0), ya = vget(&g_vp_[0], q, 1);
        dslogv("  pieza tex=%u xy=(%.1f,%.1f)-(%.1f,%.1f) uv=(%.4f,%.4f)-(%.4f,%.4f) v0=(%.1f,%.1f|%.4f,%.4f)",
              tx, qx0, qy0, qx1, qy1, qu0, qv0, qu1, qv1, xa, ya, ua, va);
      }
      g_draw_dump_quads = 1;
    }
  }
  // On-screen touch controls: the game composes the 480x320 screen in its own FBO
  // (fbB): 1) the 4:3 playfield, a quad (27,0)-(453,320); 2) side frame pieces; 3) touch buttons
  // (POWER UP/LOCK 64x64 at (315,255), and a group with II pause, LASER, LEFT/RIGHT SHOT); 4) a full-screen
  // flash. While the controller is in use, the small quads (<=80x80 = buttons) of that FBO are skipped.
  if (GAME_DS && a == GL_TRIANGLE_STRIP && c == 4 && g_vp_[0].p && g_cur_fb == g_fbB && g_fbB && g_play_frame && !ui_touch_mode_c() && !g_cursor_vis) {
    // button glow drawn as a 4-vertex strip: hidden if it is over a known button
    float x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    for (int i = b; i < b + 4; i++) { float x = vget(&g_vp_[0], i, 0), y = vget(&g_vp_[0], i, 1); if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
    float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
    static const float br[4][4] = {{312, 252, 382, 322}, {0, 0, 60, 40}, {420, 188, 476, 244}, {394, 260, 480, 316}};
    for (int k = 0; k < 4; k++) if (cx >= br[k][0] && cx <= br[k][2] && cy >= br[k][1] && cy <= br[k][3] && x1 - x0 <= 160 && y1 - y0 <= 160) { gl_leave(); return; }
  }
  if (GAME_DS && a == GL_TRIANGLES && g_vp_[0].p && c >= 6 && c % 6 == 0 && c <= 96) {
    if (c == 6) {   // is this the playfield quad? -> this FBO is the composed screen
      float x0 = vget(&g_vp_[0], b, 0), y0 = vget(&g_vp_[0], b, 1), x1 = x0, y1 = y0;
      for (int i = b + 1; i < b + 6; i++) { float x = vget(&g_vp_[0], i, 0), y = vget(&g_vp_[0], i, 1); if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
      // Besides the known quad (27,0)-(453,320), any large centred quad that draws the playfield FBO
      // texture off screen. After a save data reset the game's screen options went back to their defaults and
      // the playfield was no longer at (27..453): without this, gameplay was not detected (touch controls
      // visible, pause/quit with buttons broken).
      int known = fabsf(x0 - 27) < 2 && fabsf(x1 - 453) < 2 && fabsf(y0) < 2 && fabsf(y1 - 320) < 2;
      int generic = !known && !screen_bound() && is_rt_tex(ts_get()->tex) && fabsf(x0 + x1 - 480) < 6 && x1 - x0 >= 200 && y1 - y0 >= 200;
      if (is_rt_tex(ts_get()->tex)) {   // diagnostics: where the playfield texture is drawn (first few times)
        static int dn; if (dn < 6 && !known) { dn++; dslogv("diag: quad with FBO texture (tex %u) in fb %u%s: (%.0f,%.0f)-(%.0f,%.0f)",
          ts_get()->tex, g_cur_fb, screen_bound() ? " (screen)" : "", x0, y0, x1, y1); }
      }
      if (known || generic) {
        if (g_fbB != g_cur_fb) { g_fbB = g_cur_fb; dslogv("game composed screen: fb %u", g_fbB); }
        if (fabsf(x0 - g_pf_x0) > 1 || fabsf(x1 - g_pf_x1) > 1) {
          dslogv("[GPU-bound] playfield in the composed screen: (%.0f,%.0f)-(%.0f,%.0f)%s", x0, y0, x1, y1, known ? "" : " (different screen mode)");
          g_pf_x0 = x0; g_pf_x1 = x1;
        }
        g_play_frame = 1; g_since_play = 0;
      }
    }
    extern int ui_touch_mode(void); extern int ui_talk_active(void);
    int hide_buttons = !ui_touch_mode() && !g_cursor_vis, hide_frame = g_bezel_state == 1 && !ui_talk_active();
    // only in gameplay frames: in menus the same FBO composes screens with small pieces (logo, Back…)
    if (g_cur_fb == g_fbB && g_fbB && g_play_frame && (hide_buttons || hide_frame)) {
      int run = -1;
      for (int q = b; q < b + c; q += 6) {
        float x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (int i = q; i < q + 6; i++) { float x = vget(&g_vp_[0], i, 0), y = vget(&g_vp_[0], i, 1); if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
        int frame = x1 <= g_pf_x0 + 3 || x0 >= g_pf_x1 - 3;   // side frame piece (outside the playfield), 27x240 and 27x80 pieces
        // button: a small piece, or a piece (e.g. the press glow) centred over a known button
        static const float br[4][4] = {{312, 252, 382, 322}, {0, 0, 60, 40}, {420, 188, 476, 244}, {394, 260, 480, 316}};
        float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2; int on_btn = 0;
        for (int k = 0; k < 4; k++) if (cx >= br[k][0] && cx <= br[k][2] && cy >= br[k][1] && cy <= br[k][3]) on_btn = 1;
        int button = !frame && (((x1 - x0) <= 80 && (y1 - y0) <= 80) || (on_btn && (x1 - x0) <= 160 && (y1 - y0) <= 160));
        int skip = (button && hide_buttons) || (frame && hide_frame);
        // SKIP button of cutscenes and credits (top right, peeks out under the character bezel).
        // With the bezel on, it is drawn shifted left, inside the playfield; input.c shifts the tap the same way.
        if (!skip && hide_frame && !frame && x0 >= 400 && x1 > g_pf_x1 - 2 && y1 <= 40 && (x1 - x0) <= 80) {
          float dx = x1 - (g_pf_x1 - 2);
          if (run >= 0) { glDrawArrays(a, run, q - run); run = -1; }
          GLenum mm = g_mm; glMatrixMode(GL_MODELVIEW); glPushMatrix();
          glTranslatef(-dx, 0, 0); glDrawArrays(a, q, 6); glPopMatrix(); glMatrixMode(mm);
          g_skip_r[0] = x0 - dx; g_skip_r[1] = y0; g_skip_r[2] = x1 - dx; g_skip_r[3] = y1; g_skip_dx = dx; g_skip_frame = g_frame_no;
          static int slog; if (slog < 4) { slog++; dslogv("skip button moved %.0f px left: (%.0f,%.0f)-(%.0f,%.0f)", dx, x0, y0, x1, y1); }
          continue;
        }
        static int logged; if (logged < 16) { logged++; dslogv("quad in the composed screen (%.0f,%.0f)-(%.0f,%.0f): %s", x0, y0, x1, y1, button ? "button" : frame ? "adorno lateral" : "otro"); }
        if (skip) { if (run >= 0) { glDrawArrays(a, run, q - run); run = -1; } }
        else if (run < 0) run = q;
      }
      if (run >= 0) glDrawArrays(a, run, b + c - run);
      gl_leave(); return;
    }
  }
  glDrawArrays(a, b, c); gl_leave();
}
static void w_glEnable(GLenum a) {
  { static int n; if (a == GL_SCISSOR_TEST && n < 20) { n++; dslogv("diag: glEnable(SCISSOR_TEST) on fb %u", g_cur_fb); } }
  gl_enter(); glEnable(a); gl_leave();
}
WV(glEnableClientState, (GLenum a), (a))
WV(glFlush, (void), ())
WV(glGenTextures, (GLsizei a, GLuint *b), (a, b))
WR(GLenum, glGetError, (void), ())
WV(glLoadIdentity, (void), ())
static void w_glMatrixMode(GLenum a) { gl_enter(); g_mm = a; glMatrixMode(a); gl_leave(); }
static void w_glTexCoordPointer(GLint a, GLenum b, GLsizei c, const void *d) { gl_enter(); g_vp_[2].sz = a; g_vp_[2].ty = b; g_vp_[2].st = c; g_vp_[2].p = d; glTexCoordPointer(a, b, c, d); gl_leave(); }
static void w_glTexImage2D(GLenum a, GLint b, GLint c, GLsizei d, GLsizei e, GLint f, GLenum g, GLenum h, const void *i) {
  gl_enter();
  static uint64_t last_end; uint64_t t0 = sceKernelGetProcessTimeWide();
  glTexImage2D(a, b, c, d, e, f, g, h, i);
  uint64_t t1 = sceKernelGetProcessTimeWide();
  if (!b && d * e >= 512 * 512) gfx_boost_hint();
  if (!b && d * e >= 256 * 256) {
    double up = (t1 - t0) / 1000.0, gap = last_end && t0 - last_end < 5000000 ? (t0 - last_end) / 1000.0 : -1;
    dslogv("%s texture upload %dx%d type=%#x: %.1f ms inside vitaGL (GL lock held); %.0f ms since previous upload (game reading/decompressing)%s",
          up > 30 ? "[CPU-bound]" : "[OK]", d, e, h, up, gap, up > 30 ? " [CPU-bound: texture format conversion on CPU]" : "");
  }
  last_end = t1;
  if (!b) { TState *ts = ts_get(); uint32_t id = ts->tex;
    if (id < TEXNAMES) { memcpy(g_tex_file[id], ts->last_file, 16); g_tex_w[id] = d; g_tex_h[id] = e; } }
  if (!b) tex_log("glTexImage2D", g, h, d, e, d * e * (h == GL_UNSIGNED_BYTE ? 4 : 2));
  { static GLenum seen[8]; int k; for (k = 0; k < 8 && seen[k] && seen[k] != h; k++);
    if (k < 8 && !seen[k] && !b) { seen[k] = h; dslogv("diag: first texture upload of type %#x format %#x (%dx%d) from game+%#x", h, g, d, e, GAMEADDR(__builtin_return_address(0))); } }
  gl_leave();
}
WV(glTexParameteri, (GLenum a, GLenum b, GLint c), (a, b, c))
static void w_glVertexPointer(GLint a, GLenum b, GLsizei c, const void *d) { gl_enter(); g_vp_[0].sz = a; g_vp_[0].ty = b; g_vp_[0].st = c; g_vp_[0].p = d; glVertexPointer(a, b, c, d); gl_leave(); }
static const struct { const char *n; void *p; } g_gl[] = {
  {"_glGenFramebuffersOES", ios_glGenFramebuffersOES}, {"_glDeleteFramebuffersOES", ios_glDeleteFramebuffersOES},
  {"_glBindFramebufferOES", ios_glBindFramebufferOES}, {"_glGenRenderbuffersOES", ios_glGenRenderbuffersOES},
  {"_glBindRenderbufferOES", ios_glBindRenderbufferOES}, {"_glRenderbufferStorageOES", ios_glRenderbufferStorageOES},
  {"_glFramebufferRenderbufferOES", ios_glFramebufferRenderbufferOES}, {"_glFramebufferTexture2DOES", ios_glFramebufferTexture2DOES},
  {"_glCheckFramebufferStatusOES", ios_glCheckFramebufferStatusOES}, {"_glGetRenderbufferParameterivOES", ios_glGetRenderbufferParameterivOES},
  {"_glGetIntegerv", ios_glGetIntegerv}, {"_glViewport", ios_glViewport}, {"_glScissor", ios_glScissor},
  {"_glClearColor", ios_glClearColor}, {"_glColor4f", ios_glColor4f}, {"_glOrthof", ios_glOrthof},
  {"_glTranslatef", ios_glTranslatef}, {"_glTexParameterf", ios_glTexParameterf}, {"_glAlphaFunc", ios_glAlphaFunc},
  {"_glBindBuffer", w_glBindBuffer}, {"_glBindTexture", w_glBindTexture}, {"_glBlendFunc", w_glBlendFunc},
  {"_glClear", w_glClear}, {"_glColorPointer", w_glColorPointer}, {"_glCompressedTexImage2D", w_glCompressedTexImage2D},
  {"_glDeleteTextures", w_glDeleteTextures}, {"_glDisable", w_glDisable}, {"_glDisableClientState", w_glDisableClientState},
  {"_glDrawArrays", w_glDrawArrays}, {"_glEnable", w_glEnable}, {"_glEnableClientState", w_glEnableClientState},
  {"_glFlush", w_glFlush}, {"_glGenTextures", w_glGenTextures}, {"_glGetError", w_glGetError},
  {"_glLoadIdentity", w_glLoadIdentity}, {"_glMatrixMode", w_glMatrixMode}, {"_glTexCoordPointer", w_glTexCoordPointer},
  {"_glTexImage2D", w_glTexImage2D}, {"_glTexParameteri", w_glTexParameteri}, {"_glVertexPointer", w_glVertexPointer},
};
uintptr_t gl_resolve_symbol(const char *name) {
  if (strncmp(name, "_gl", 3)) return 0;
  for (unsigned i = 0; i < sizeof(g_gl) / sizeof(g_gl[0]); i++) if (!strcmp(g_gl[i].n, name)) return (uintptr_t)g_gl[i].p;
  return 0;
}
