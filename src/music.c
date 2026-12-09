// Stage Music (1.1): the user's MP3s of the two arrange albums replace the game's music track by track
// (Options Menu -> STAGE MUSIC; claude/PLAN-1.1-musica.md).
//  - Files: anywhere inside ux0:data/mushihimesama/music/, any name. They are recognised by their AUDIO DATA (ID3/APE
//    tags skipped): first by its size (the 20 known tracks all differ), then by SHA-1, checked once in the background
//    and cached in music_cache.dat with the seek table of the file.
//  - Loops: start S and end E measured in samples on the decoded output of dr_mp3 0.7.5 (this same decoder), verified
//    by ear by the user. Every time the stream reaches E it goes back to S, with a 1024-frame crossfade
//    (E-1024..E fading out, S-1024..S fading in) that hides the half-sample offset of the Matsuri album.
//  - Playback: the game's own player (evacBgmPlayer) keeps running untouched (its thread, render callback, stop,
//    fades); the mixer only takes the samples from our stream instead, with the player's volume, pan and pause,
//    computed as its render callback does (game+0x1a3f0: pause = silence and no advance; gain = volume x
//    cos/sin(pan x pi/2)). Decoding runs on its own thread (core 2, below the mixer) into a 1.5 s ring buffer.
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/audiodec.h>
#include <psp2/sysmodule.h>
#include <malloc.h>
#include "ds.h"

#define DR_MP3_IMPLEMENTATION
#define DR_MP3_NO_STDIO
#include "dr_mp3.h"
// measurement lines: kept in test builds
#define mlogv(...) do { if (DS_VERBOSE || TEST_BUILD) dslog(__VA_ARGS__); } while (0)

#define NMU 11                                // tracks (overlay.c MU_*): select, stage 1-5, boss, last boss, tlb, stage clear, ending
#define MUSIC_DIR GAME_DIR "/music"
#define CACHE_FILE GAME_DIR "/music_cache.dat"
#define NPTS 128                              // seek points per file
#define XF 1024                               // loop crossfade (frames)
#define RING 65536                            // decoded frames ahead (1.49 s at 44.1 kHz), power of two
#define CHUNK 1152
#define MAXSTREAM 6                           // players can overlap (fade-out + new track) or stay alive unused for a while
static const char *const g_track_name[NMU] = {"Select", "Stage 1", "Stage 2", "Stage 3", "Stage 4", "Stage 5", "Boss",
                                              "Last Boss", "True Last Boss", "Stage Clear", "Ending"};
static const char *const g_album_name[2] = {"Matsuri", "Arrange"};

typedef struct { uint32_t audio_size; const char *sha1; uint32_t S, E; } KnownTrack;
static const KnownTrack g_known[2][NMU] = {
  { // Matsuri: Cave Festival ver1.5 Arrange Album (CVAS-009)
    {2458644u, "61aa6d3aed815261b893f66ed69d2fe5f317c5af", 50715u, 1027700u},   // M01 Matsuri Select
    {8721762u, "b3ee3e869bafe8c056d9daad99becaeb0f9ebd44", 50715u, 4425438u},   // M02 Matsuri Stage 1
    {7874350u, "c15eee6589c7abe5d76179a83c0371e86c952d35", 50715u, 3924602u},   // M05 Matsuri Stage 2
    {7828374u, "219b6bec5b3f97e931e83fe894b37ef4ba197a00", 48510u, 4017513u},   // M06 Matsuri Stage 3
    {10122970u, "fe31cbe40758b2e4b89af3981cac34481c580abe", 734265u, 5448964u},   // M07 Matsuri Stage 4
    {10754088u, "c4a3bd8fc6d2dace3469b41c6f50c6b7274c33af", 632835u, 5888341u},   // M08 Matsuri Stage 5
    {5825305u, "9ff182e80cc7749db68c3757a386bba8a2d688df", 313110u, 3008725u},   // M03 Matsuri Boss
    {5108505u, "3eba37258e4000b7d0987c6d8d6a19f9056b768c", 332955u, 2626157u},   // M09 Matsuri Last Boss
    {8423966u, "60b4eebebe46835347db2340ab8e2bee56807167", 37485u, 4634914u},   // M10 Matsuri True Last Boss
    {1930970u, "254a3fbb248e8c80c44a0b77aa613ac3695b29c9", 549045u, 1226421u},   // M04 Matsuri Stage Clear
    {6830497u, "3a64fd5b2e92b168f0747b31b1e2b481ff41b75e", 1364895u, 3918287u},   // M11 Matsuri Ending (loops: epilogue + credits are longer than the MP3, test3)
  },
  { // Arrange: Special Arrange Album (CVAS-010)
    {5373909u, "40537bc6e302ca8c94f247055942dc910950f514", 70560u, 2024529u},   // A01 Arrange Select
    {12001697u, "51fe572f5f7e091abb80a1256034b1a263137bc9", 291060u, 4665780u},   // A02 Arrange Stage 1
    {9147035u, "a3c210dfd39bc6a6a451cf0804e65a5c29bf1a53", 205065u, 3525536u},   // A05 Arrange Stage 2
    {11268178u, "0f5b8c018622e45d41bf5058fe4b24f48c0a442c", 1005480u, 4837618u},   // A06 Arrange Stage 3
    {15047574u, "63b569db47f46c9f896219c17600c786e5720364", 277830u, 5765830u},   // A07 Arrange Stage 4
    {14921142u, "745a8be9007aa895119796fc6229903893f00605", 778365u, 6033867u},   // A08 Arrange Stage 5
    {12193958u, "799c077c988b413c4a97be11679ec7e6a409b8c1", 326340u, 4767178u},   // A03 Arrange Boss
    {7108440u, "c49652666d36ec3cb9e6f9bf92c194a74c651f45", 454230u, 2953230u},   // A09 Arrange Last Boss
    {11997517u, "57960816e83121c2c75dfc3c99b1ab4642ef0e86", 160965u, 4570965u},   // A10 Arrange True Last Boss
    {2238170u, "5de41db2cc635770f5ed2d952c01e126f9089a9d", 355005u, 1078697u},   // A04 Arrange Stage Clear
    {9910856u, "bd5b25c64cd3765ac7dac3fd1a530afa05605705", 70560u, 3722041u},   // A13 Arrange Ending (loops)
  },
};

// ---------------- SHA-1 (only for recognising the files) ----------------
typedef struct { uint32_t h[5]; uint64_t len; uint8_t buf[64]; uint32_t n; } Sha1;
#define ROL(x, k) (((x) << (k)) | ((x) >> (32 - (k))))
static void sha1_block(Sha1 *s, const uint8_t *p) {
  uint32_t w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[i * 4] << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
  for (int i = 16; i < 80; i++) w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; } else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; } else { f = b ^ c ^ d; k = 0xCA62C1D6; }
    uint32_t t = ROL(a, 5) + f + e + k + w[i]; e = d; d = c; c = ROL(b, 30); b = a; a = t;
  }
  s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
static void sha1_init(Sha1 *s) { static const uint32_t h0[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0}; memcpy(s->h, h0, sizeof h0); s->len = 0; s->n = 0; }
static void sha1_update(Sha1 *s, const uint8_t *p, uint32_t n) {
  s->len += n;
  while (n) { uint32_t k = 64 - s->n; if (k > n) k = n; memcpy(s->buf + s->n, p, k); s->n += k; p += k; n -= k; if (s->n == 64) { sha1_block(s, s->buf); s->n = 0; } }
}
static void sha1_hex(Sha1 *s, char *out) {
  uint64_t bits = s->len * 8; uint8_t pad = 0x80; sha1_update(s, &pad, 1); pad = 0;
  while (s->n != 56) sha1_update(s, &pad, 1);
  uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = bits >> (56 - 8 * i); sha1_update(s, l, 8);
  for (int i = 0; i < 20; i++) sprintf(out + i * 2, "%02x", (s->h[i / 4] >> (24 - 8 * (i % 4))) & 0xff);
}

// ---------------- files found on the memory card ----------------
enum { ST_NONE = 0, ST_PENDING, ST_OK, ST_BAD };   // BAD: same size, different audio (the whole file loops, no measured loop)
typedef struct {
  char path[256]; int64_t fsize; SceDateTime mtime; uint32_t a0, a1;   // audio data = bytes [a0, a1) of the file
  int32_t status; uint32_t npts; drmp3_seek_point pts[NPTS];
  // hardware decoder (1.1 test4): hw 1 = checked on this Vita, its output matches dr_mp3 sample for sample (after hw_d
  // samples); -1 = not usable (dr_mp3 is used). The only jump a loop needs is to S - XF: hw_j / hw_off = the MP3 frame
  // where decoding restarts for it (16 frames before) and its byte offset.
  int32_t hw, hw_d; uint32_t hw_j, hw_off;
} Found;
static Found g_found[2][NMU];
static volatile int g_scan_done, g_want[2][NMU];
int music_have(int track, int album) {
  if (track < 0 || track >= NMU || album < 1 || album > 2) return album == 0;
  int s = g_found[album - 1][track].status; return s == ST_PENDING || s == ST_OK || s == ST_BAD;
}

// file with its own position: a read that fails (for example after the Vita sleeps) reopens it and retries once
typedef struct { SceUID fd; int64_t off, size; const char *path; Sha1 *sha; uint32_t a0, a1; int64_t hashed; uint64_t io_us; } MFile;
static int mf_open(MFile *f, const char *path) { memset(f, 0, sizeof *f); f->path = path; f->fd = sceIoOpen(path, SCE_O_RDONLY, 0);
  if (f->fd < 0) return 0; f->size = sceIoLseek(f->fd, 0, SCE_SEEK_END); sceIoLseek(f->fd, 0, SCE_SEEK_SET); return 1; }
static void mf_close(MFile *f) { if (f->fd >= 0) sceIoClose(f->fd); f->fd = -1; }
static size_t mf_read(void *u, void *buf, size_t n) {
  MFile *f = u; uint64_t t0 = sceKernelGetProcessTimeWide();
  int r = sceIoRead(f->fd, buf, n);
  if (r < 0) {
    dslog("[warning] music: read error %08x in %s, file reopened", r, f->path);
    sceIoClose(f->fd); f->fd = sceIoOpen(f->path, SCE_O_RDONLY, 0);
    if (f->fd >= 0 && sceIoLseek(f->fd, f->off, SCE_SEEK_SET) == f->off) r = sceIoRead(f->fd, buf, n);
  }
  f->io_us += sceKernelGetProcessTimeWide() - t0;
  if (r <= 0) return 0;
  if (f->sha && f->off <= f->hashed && f->off + r > f->hashed && f->hashed < f->a1) {   // contiguous: hash the new part of the audio data
    int64_t s = f->hashed > f->a0 ? f->hashed : f->a0, e = f->off + r < f->a1 ? f->off + r : f->a1;
    if (e > s) sha1_update(f->sha, (uint8_t *)buf + (s - f->off), e - s);
    f->hashed = f->off + r;
  }
  f->off += r; return r;
}
static drmp3_bool32 mf_seek(void *u, int offset, drmp3_seek_origin o) {
  MFile *f = u; int64_t to = o == DRMP3_SEEK_SET ? offset : o == DRMP3_SEEK_CUR ? f->off + offset : f->size + offset;
  if (to < 0) return DRMP3_FALSE;
  int64_t r = sceIoLseek(f->fd, to, SCE_SEEK_SET);
  if (r != to) { sceIoClose(f->fd); f->fd = sceIoOpen(f->path, SCE_O_RDONLY, 0); if (f->fd < 0 || sceIoLseek(f->fd, to, SCE_SEEK_SET) != to) return DRMP3_FALSE; }
  f->off = to; return DRMP3_TRUE;
}
static drmp3_bool32 mf_tell(void *u, drmp3_int64 *c) { *c = ((MFile *)u)->off; return DRMP3_TRUE; }

// audio data of an MP3 file: without the ID3v2 tag(s) at the start and the APE / ID3v1 tags at the end
static int audio_span(const char *path, int64_t size, uint32_t *a0, uint32_t *a1) {
  SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0); if (fd < 0) return 0;
  uint8_t h[10]; int64_t s = 0, e = size;
  for (int k = 0; k < 4; k++) {
    if (sceIoLseek(fd, s, SCE_SEEK_SET) != s || sceIoRead(fd, h, 10) != 10 || memcmp(h, "ID3", 3)) break;
    s += 10 + ((h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127)) + ((h[5] & 0x10) ? 10 : 0);
  }
  uint8_t t[128];
  if (e - s >= 128 && sceIoLseek(fd, e - 128, SCE_SEEK_SET) == e - 128 && sceIoRead(fd, t, 128) == 128 && !memcmp(t, "TAG", 3)) e -= 128;
  if (e - s >= 32 && sceIoLseek(fd, e - 32, SCE_SEEK_SET) == e - 32 && sceIoRead(fd, t, 32) == 32 && !memcmp(t, "APETAGEX", 8)) {
    uint32_t sz = t[12] | t[13] << 8 | t[14] << 16 | (uint32_t)t[15] << 24; e -= sz + ((t[23] & 0x80) ? 32 : 0);
  }
  sceIoClose(fd);
  if (s >= e) return 0;
  *a0 = s; *a1 = e; return 1;
}

// ---------------- cache: verified files and their seek tables ----------------
typedef struct { char magic[4]; uint32_t version; Found f[2][NMU]; } Cache;
static Cache *g_cache;
static void cache_load(void) {
  g_cache = calloc(1, sizeof(Cache));
  SceUID fd = sceIoOpen(CACHE_FILE, SCE_O_RDONLY, 0);
  if (fd >= 0) {
    if (sceIoRead(fd, g_cache, sizeof(Cache)) != sizeof(Cache) || memcmp(g_cache->magic, "MMC3", 4) || g_cache->version != sizeof(Found))
      memset(g_cache, 0, sizeof(Cache));
    sceIoClose(fd);
  }
}
static void cache_save(void) {
  memcpy(g_cache->magic, "MMC3", 4); g_cache->version = sizeof(Found);   // (MMC1 = 1.1 test1-2, 10 tracks; MMC2 = test3; MMC3 = test4, hardware check)
  for (int a = 0; a < 2; a++) for (int t = 0; t < NMU; t++) if (g_found[a][t].status == ST_OK || g_found[a][t].status == ST_BAD) g_cache->f[a][t] = g_found[a][t];
  SceUID fd = sceIoOpen(CACHE_FILE, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  if (fd >= 0) { sceIoWrite(fd, g_cache, sizeof(Cache)); sceIoClose(fd); }
}

static int g_nfiles;
static void scan_dir(const char *dir, int depth) {
  SceUID d = sceIoDopen(dir); if (d < 0) { if (!depth) dslog("stage music: folder %s not found (the game's music is used)", dir); return; }
  SceIoDirent e;
  while (sceIoDread(d, &e) > 0) {
    if (e.d_name[0] == '.') continue;
    char path[256]; if (snprintf(path, sizeof path, "%s/%s", dir, e.d_name) >= (int)sizeof path) continue;
    if (SCE_S_ISDIR(e.d_stat.st_mode)) { if (depth < 4) scan_dir(path, depth + 1); continue; }
    size_t n = strlen(e.d_name); if (n < 4 || strcasecmp(e.d_name + n - 4, ".mp3")) continue;
    g_nfiles++;
    uint32_t a0, a1; if (!audio_span(path, e.d_stat.st_size, &a0, &a1)) continue;
    int hit = 0;
    for (int a = 0; a < 2 && !hit; a++) for (int t = 0; t < NMU && !hit; t++) if (g_known[a][t].audio_size == a1 - a0) {
      hit = 1; Found *f = &g_found[a][t];
      if (f->status) { dslog("stage music: %s is a second copy of %s %s, ignored", path, g_album_name[a], g_track_name[t]); break; }
      Found *c = &g_cache->f[a][t];
      if ((c->status == ST_OK || c->status == ST_BAD) && !strcmp(c->path, path) && c->fsize == e.d_stat.st_size &&
          !memcmp(&c->mtime, &e.d_stat.st_mtime, sizeof c->mtime) && c->a0 == a0 && c->a1 == a1) { *f = *c; continue; }   // known from a previous start
      memset(f, 0, sizeof *f); strcpy(f->path, path); f->fsize = e.d_stat.st_size; f->mtime = e.d_stat.st_mtime; f->a0 = a0; f->a1 = a1;
      f->status = ST_PENDING;
    }
  }
  sceIoDclose(d);
}

// ---------------- hardware MP3 decoder (sceAudiodec, 1.1 test4) ----------------
// test3: dr_mp3 cost 0.58 ms of CPU per 16.7 ms frame (with the mixer, ~0.9 ms of the 1 ms audio budget). The Vita's
// codec engine decodes MP3 without the CPU. Its output is the raw MP3 stream (every frame, 1152 samples, no gapless
// trimming): hw sample (k + hw_d) = dr_mp3 sample k. hw_d and the loop jump are checked on the Vita for every file
// against dr_mp3 (hw_check); a file that does not match stays on dr_mp3.
#define HW_K 16                                   // frames decoded and discarded before a jump target (bit reservoir, overlap)
#define HW_ES SCE_AUDIODEC_ROUND_UP(SCE_AUDIODEC_MP3_MAX_ES_SIZE)
#define HW_PCM SCE_AUDIODEC_ROUND_UP(1152 * 4)
static volatile int g_hw_lib;                     // 0 not tried, 1 ready, -1 not available
static int hw_lib(void) {
  if (g_hw_lib) return g_hw_lib > 0;
  int m = sceSysmoduleLoadModule(SCE_SYSMODULE_AVCDEC);
  SceAudiodecInitParam ip; memset(&ip, 0, sizeof ip); ip.mp3.size = sizeof ip.mp3; ip.mp3.totalStreams = MAXSTREAM + 1;
  int r = sceAudiodecInitLibrary(SCE_AUDIODEC_TYPE_MP3, &ip);
  g_hw_lib = (r >= 0 || r == (int)SCE_AUDIODEC_ERROR_ALREADY_INITIALIZED) ? 1 : -1;
  dslog("%s stage music: hardware MP3 decoder %s (module %08x, library %08x)", g_hw_lib > 0 ? "[OK]" : "[CPU-bound] [warning]",
        g_hw_lib > 0 ? "ready" : "not available, MP3s are decoded by the CPU [CPU-bound: software decoding]", m, r);
  return g_hw_lib > 0;
}
// MPEG-1 Layer III frame length from its header (0: not a frame)
static int mp3_frame_len(const uint8_t *h) {
  static const int br[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
  static const int sr[4] = {44100, 48000, 32000, 0};
  if (h[0] != 0xFF || (h[1] & 0xFE) != 0xFA) return 0;   // sync, MPEG-1, layer III
  int b = br[h[2] >> 4], r = sr[(h[2] >> 2) & 3]; if (!b || !r) return 0;
  return 144000 * b / r + ((h[2] >> 1) & 1);
}
#define HW_BUF 65536                              // file data read in 64 KiB blocks (test4: one read + seek per MP3 frame)
typedef struct {
  SceAudiodecCtrl c; SceAudiodecInfo info; uint8_t *es; int16_t *pcm; int ok;
  MFile *mf; int64_t next; uint32_t a1; uint32_t frame; int fn, fi;   // fn samples in pcm, fi next to give
  uint8_t *buf; int64_t boff; uint32_t blen;                          // file bytes [boff, boff + blen)
} Hw;
static int hw_open(Hw *h, MFile *mf, uint32_t a0, uint32_t a1) {
  memset(h, 0, sizeof *h);
  if (!hw_lib()) return 0;
  h->es = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, HW_ES); h->pcm = memalign(SCE_AUDIODEC_ALIGNMENT_SIZE, HW_PCM); h->buf = malloc(HW_BUF);
  if (!h->es || !h->pcm || !h->buf) { free(h->es); free(h->pcm); free(h->buf); return 0; }
  h->info.mp3.size = sizeof h->info.mp3; h->info.mp3.ch = 2; h->info.mp3.version = SCE_AUDIODEC_MP3_MPEG_VERSION_1;
  h->c.size = sizeof h->c; h->c.pEs = h->es; h->c.maxEsSize = SCE_AUDIODEC_MP3_MAX_ES_SIZE; h->c.pPcm = h->pcm; h->c.maxPcmSize = HW_PCM;
  h->c.wordLength = SCE_AUDIODEC_WORD_LENGTH_16BITS; h->c.pInfo = &h->info;
  int r = sceAudiodecCreateDecoder(&h->c, SCE_AUDIODEC_TYPE_MP3);
  if (r < 0) { dslog("[warning] stage music: hardware decoder not created (%08x)", r); free(h->es); free(h->pcm); free(h->buf); return 0; }
  h->ok = 1; h->mf = mf; h->next = a0; h->a1 = a1; return 1;
}
static void hw_close(Hw *h) { if (h->ok) sceAudiodecDeleteDecoder(&h->c); free(h->es); free(h->pcm); free(h->buf); memset(h, 0, sizeof *h); }
// n bytes of the file at off into dst, through the 64 KiB block buffer; returns the bytes copied
static uint32_t hw_fetch(Hw *h, int64_t off, uint8_t *dst, uint32_t n) {
  if (off < h->boff || off + n > h->boff + h->blen) {
    uint32_t want = h->a1 - off < HW_BUF ? (uint32_t)(h->a1 - off) : HW_BUF;
    h->blen = 0; h->boff = off;
    if ((h->mf->off != off && !mf_seek(h->mf, (int)off, DRMP3_SEEK_SET))) return 0;
    while (h->blen < want) { size_t r = mf_read(h->mf, h->buf + h->blen, want - h->blen); if (!r) break; h->blen += r; }
  }
  uint32_t k = off + n <= h->boff + h->blen ? n : (uint32_t)(h->boff + h->blen - off);
  memcpy(dst, h->buf + (off - h->boff), k); return k;
}
// decodes the frame at h->next; returns its samples (0 is possible right after a jump: no bit reservoir yet),
// -2 at the end of the audio data, -1 on an error
static int hw_frame(Hw *h) {
  if (h->next + 4 > h->a1) return -2;
  uint32_t n = h->a1 - h->next < SCE_AUDIODEC_MP3_MAX_ES_SIZE ? h->a1 - h->next : SCE_AUDIODEC_MP3_MAX_ES_SIZE;
  uint32_t got = hw_fetch(h, h->next, h->es, n);
  if (got < 4) return -2;
  memset(h->es + got, 0, HW_ES - got);
  int len = mp3_frame_len(h->es); if (!len || h->next + len > h->a1) return -2;
  h->c.inputEsSize = 0; h->c.outputPcmSize = 0;
  int r = sceAudiodecDecode(&h->c);
  if (r < 0) { static int k; if (k++ < 5) dslog("[warning] stage music: hardware decoder error %08x at byte %lld", r, (long long)h->next); return -1; }
  h->next += len; h->frame++;
  h->fn = h->c.outputPcmSize / 4; h->fi = 0; return h->fn;
}
// n frames of decoded audio (stereo s16); fewer at the end of the file or on an error
static uint32_t hw_read(Hw *h, uint32_t n, int16_t *out) {
  uint32_t done = 0;
  int empty = 0;
  while (done < n) {
    if (h->fi >= h->fn) { if (hw_frame(h) < 0 || (h->fn == 0 && ++empty > 4)) break; continue; }
    uint32_t k = h->fn - h->fi; if (k > n - done) k = n - done;
    if (out) memcpy(out + done * 2, h->pcm + h->fi * 2, k * 4);
    h->fi += k; done += k;
  }
  return done;
}
// restart decoding at MP3 frame j (byte offset off): HW_K frames are decoded and dropped first, then `skip` samples
static int hw_seek(Hw *h, uint32_t jj, uint32_t off, uint32_t skip_frames, uint32_t skip) {
  sceAudiodecClearContext(&h->c);
  h->next = off; h->frame = jj; h->fn = h->fi = 0; h->blen = 0;   // (the block buffer is reloaded from the jump target)
  for (uint32_t i = 0; i < skip_frames; i++) if (hw_frame(h) < 0) return 0;
  h->fn = h->fi = 0;
  return hw_read(h, skip, NULL) == skip;
}
// byte offset of MP3 frame j (counted from the first frame of the audio data)
static int64_t frame_offset(MFile *mf, uint32_t a0, uint32_t a1, uint32_t j) {
  int64_t p = a0; uint8_t hd[4];
  for (uint32_t i = 0; i < j; i++) {
    if (p + 4 > a1 || !mf_seek(mf, (int)p, DRMP3_SEEK_SET) || mf_read(mf, hd, 4) != 4) return -1;
    int len = mp3_frame_len(hd); if (!len) return -1;
    p += len;
  }
  return p;
}
// On this Vita, for one verified file: does the hardware decoder give dr_mp3's samples (offset hw_d), also after the
// loop jump? Result in f->hw. Runs on the file check thread (core 1), once per file (cached).
static void hw_check(Found *f, const KnownTrack *k) {
  f->hw = -1;
  if (!k->E || !hw_lib()) return;
  const uint32_t P = 5 * 44100, W = 4096, DMAX = 6000, NF = (P + W + DMAX) / 1152 + 2;
  int16_t *raw = malloc(NF * 1152 * 4), *ref = malloc((P + W) * 4), *a = malloc(W * 4), *b = malloc(W * 4);
  MFile mh, md; Hw h; drmp3 *m = malloc(sizeof(drmp3)); int hw_open_ok = 0, md_ok = 0;
  const char *why = "memory";
  if (!raw || !ref || !a || !b || !m) goto out;
  why = "open"; if (!mf_open(&mh, f->path)) goto out;
  if (!(hw_open_ok = hw_open(&h, &mh, f->a0, f->a1))) { mf_close(&mh); goto out; }
  if (!mf_open(&md, f->path)) goto out;
  if (!(md_ok = drmp3_init(m, mf_read, mf_seek, mf_tell, NULL, &md, NULL))) { mf_close(&md); goto out; }
  if (f->npts) drmp3_bind_seek_table(m, f->npts, f->pts);
  why = "decode";
  uint32_t got = hw_read(&h, NF * 1152, raw); if (got < P + W + DMAX) goto out;
  if (drmp3_read_pcm_frames_s16(m, P + W, ref) != P + W) goto out;
  // offset: smallest sum of differences (left channel, every 2nd sample) over W samples at 5 s
  uint64_t best = ~0ull; uint32_t d = 0;
  for (uint32_t c = 0; c <= DMAX; c++) {
    uint64_t sad = 0; const int16_t *x = raw + (P + c) * 2, *y = ref + P * 2;
    for (uint32_t i = 0; i < W; i += 2) { int e = x[i * 2] - y[i * 2]; sad += e < 0 ? -e : e; if (sad >= best) break; }
    if (sad < best) { best = sad; d = c; }
  }
  // quality over the window, both channels
  uint64_t sum = 0; int mx = 0;
  for (uint32_t i = 0; i < W * 2; i++) { int e = raw[(P + d) * 2 + i] - ref[P * 2 + i]; e = e < 0 ? -e : e; sum += e; if (e > mx) mx = e; }
  float mean = (float)sum / (W * 2);
  why = "different output";
  if (mean > 8.0f || mx > 512) { mlogv("stage music: hardware vs CPU decoder: offset %u, mean difference %.1f, max %d (expected offset %u)", d, mean, mx, m->delayInPCMFrames); goto out; }
  // the loop jump: from the frame HW_K frames before the one with sample S - XF
  uint32_t T = k->S - XF, R = T + d, j = R / 1152, jj = j >= HW_K ? j - HW_K : 0;
  why = "frame offsets";
  int64_t off = frame_offset(&mh, f->a0, f->a1, jj); if (off < 0) goto out;
  why = "jump";
  if (!hw_seek(&h, jj, (uint32_t)off, j - jj, R - j * 1152) || hw_read(&h, W, a) != W) goto out;
  if (!drmp3_seek_to_pcm_frame(m, T) || drmp3_read_pcm_frames_s16(m, W, b) != W) goto out;
  uint64_t s2 = 0; int m2 = 0;
  for (uint32_t i = 0; i < W * 2; i++) { int e = a[i] - b[i]; e = e < 0 ? -e : e; s2 += e; if (e > m2) m2 = e; }
  float mean2 = (float)s2 / (W * 2);
  why = "jump differs";
  if (mean2 > 8.0f || m2 > 512) { mlogv("stage music: hardware decoder after the loop jump: mean difference %.1f, max %d", mean2, m2); goto out; }
  f->hw_d = d; f->hw_j = jj; f->hw_off = (uint32_t)off; f->hw = 1; why = NULL;
  mlogv("stage music: hardware decoder checked: offset %u samples (CPU decoder delay %u), mean difference %.2f / max %d, after the jump %.2f / %d",
        d, m->delayInPCMFrames, mean, mx, mean2, m2);
out:
  if (why) dslog("[CPU-bound] [warning] stage music: %s: the hardware decoder does not match (%s); this file is decoded by the CPU [CPU-bound: software decoding]", f->path, why);
  if (md_ok) { drmp3_uninit(m); mf_close(&md); }
  if (hw_open_ok) { hw_close(&h); mf_close(&mh); }
  free(m); free(raw); free(ref); free(a); free(b);
}

// one pass over the file: seek table (drmp3) and SHA-1 of the audio data at the same time
static void verify(int a, int t) {
  Found *f = &g_found[a][t]; uint64_t t0 = sceKernelGetProcessTimeWide();
  Sha1 sha; sha1_init(&sha); MFile mf; if (!mf_open(&mf, f->path)) { dslog("[warning] stage music: cannot open %s", f->path); return; }
  mf.sha = &sha; mf.a0 = f->a0; mf.a1 = f->a1;
  drmp3 *m = malloc(sizeof(drmp3)); drmp3_uint32 np = NPTS; int ok = 0;
  if (m && drmp3_init(m, mf_read, mf_seek, mf_tell, NULL, &mf, NULL)) { ok = drmp3_calculate_seek_points(m, &np, f->pts); drmp3_uninit(m); }
  free(m);
  if (mf.hashed < f->a1) {   // parts the decoder did not read in order: read them here
    static uint8_t b[65536]; int64_t p = mf.hashed > f->a0 ? mf.hashed : f->a0;
    if (sceIoLseek(mf.fd, p, SCE_SEEK_SET) == p) while (p < f->a1) { int r = sceIoRead(mf.fd, b, f->a1 - p < (int64_t)sizeof b ? f->a1 - p : sizeof b); if (r <= 0) break; sha1_update(&sha, b, r); p += r; }
  }
  mf_close(&mf);
  char hex[41]; sha1_hex(&sha, hex);
  f->npts = ok ? np : 0;
  __sync_synchronize();   // seek table written before the status that lets the decoder use it
  int st = strcmp(hex, g_known[a][t].sha1) ? ST_BAD : ST_OK;
  if (st == ST_OK) hw_check(f, &g_known[a][t]);   // before the status: the decoder may use the file as soon as it is OK
  __sync_synchronize();
  f->status = st;
  dslog("%s stage music: %s %s %s (checked in %.1f s: %s, %u seek points, %s decoder)", f->status == ST_OK ? "[OK]" : "[warning]", g_album_name[a], g_track_name[t],
        f->status == ST_OK ? "verified" : "has different audio: it repeats whole, without the measured loop",
        (sceKernelGetProcessTimeWide() - t0) / 1e6, f->path, f->npts, f->hw > 0 ? "hardware" : "CPU");
}

static int scan_thread(SceSize n, void *p) {
  uint64_t t0 = sceKernelGetProcessTimeWide();
  mlogv("stage music: looking for MP3 files in %s", MUSIC_DIR);
  hw_lib();   // ready before the first track (test4: initialised by the first track, part of its start delay)
  cache_load(); scan_dir(MUSIC_DIR, 0);
  int found[2] = {0, 0}, pend = 0;
  for (int a = 0; a < 2; a++) for (int t = 0; t < NMU; t++) if (g_found[a][t].status) { found[a]++; pend += g_found[a][t].status == ST_PENDING; }
  g_scan_done = 1;
  dslog("stage music: %d MP3 files in %s; recognised Matsuri %d/11, Arrange %d/11 (%d to verify) in %.0f ms", g_nfiles, MUSIC_DIR,
        found[0], found[1], pend, (sceKernelGetProcessTimeWide() - t0) / 1000.0);
  for (int a = 0; a < 2; a++) for (int t = 0; t < NMU; t++) if (!g_found[a][t].status) mlogv("stage music: %s %s not found", g_album_name[a], g_track_name[t]);
  while (pend) {   // tracks the game asked for go first
    int ba = -1, bt = -1;
    for (int a = 0; a < 2; a++) for (int t = 0; t < NMU; t++) if (g_found[a][t].status == ST_PENDING && (ba < 0 || (g_want[a][t] && !g_want[ba][bt]))) { ba = a; bt = t; }
    if (ba < 0) break;
    verify(ba, bt); pend--; cache_save();
  }
  return 0;
}

// ---------------- streams ----------------
typedef struct {
  volatile int used, closing, ready, failed;
  void *player; int album, track;
  MFile mf; drmp3 *mp3; int bound; Hw hw; int use_hw;          // use_hw: the hardware decoder (else dr_mp3)
  uint64_t pos; uint32_t S, E; int loop;                      // loop: 1 measured S/E, 0 the whole file, -1 once (Ending)
  volatile int eof;                                           // once: the whole file is in the ring
  int16_t *ring; volatile uint32_t rw, rr; uint32_t frac;     // ring of decoded frames (44.1 kHz stereo); frac: 16-bit fraction
  int32_t gl, gr; int started; uint32_t underruns, loops; uint64_t last_mix, t_start, t_open, t_ready, t_unit; int t_logged;
  int end_logged;
} Stream;
static Stream g_st[MAXSTREAM];
static SceKernelLwMutexWork g_mmx; static int g_mmx_ok;
#define MLOCK() sceKernelLockLwMutex(&g_mmx, 1, NULL)
#define MUNLOCK() sceKernelUnlockLwMutex(&g_mmx, 1)
static SceUID g_dec_sema;
#define READY_FRAMES 2304   // decoded frames before a stream may sound (52 ms; 8192 = 186 ms up to test4)

// game file id (-[evacBgmPlayer initWithFileID:mode:]) -> track of the panel; -1: always the game's music
// (7 Game Over / Continue: user's decision; 6 ending: replaceable since 1.1 test3)
static int track_of(int file) {
  switch (file) { case 11: return 0; case 1: case 2: case 3: case 4: case 5: return file; case 0: return 6; case 8: return 7;
                  case 9: return 8; case 10: return 9; case 6: return 10; default: return -1; }
}

// called after -[evacBgmPlayer initWithFileID:mode:] (main thread), for every track the game starts
void music_player_new(void *player, int file) {
  if (!g_mmx_ok || !player) return;
  if (file == 6) {   // the game's own ending tune: loop flag and length (to compare with the MP3 and the credits)
    const uint8_t *o = player; int32_t tf, sr; memcpy(&tf, o + 0x24, 4); memcpy(&sr, o + 0x18, 4);
    mlogv("stage music: the game's ending tune: loop %d, %d frames at %d Hz (%.1f s)", o[0x99], tf, sr, sr > 0 ? (double)tf / sr : 0.0);
  }
  extern int ov_music(int); int t = track_of(file); if (t < 0) return;
  int a = ov_music(t); if (a < 1 || a > 2) return;
  Found *f = &g_found[a - 1][t];
  if (!(f->status == ST_PENDING || f->status == ST_OK || f->status == ST_BAD)) {
    dslog("stage music: %s for %s not found, the game's music plays", g_album_name[a - 1], g_track_name[t]); return;
  }
  g_want[a - 1][t] = 1;
  MLOCK();
  // streams of players the mixer has not used for 2 s (stopped, not released yet) are closed to make room
  uint64_t now = sceKernelGetProcessTimeWide();
  for (int i = 0; i < MAXSTREAM; i++) if (g_st[i].used && !g_st[i].closing && g_st[i].started && now - g_st[i].last_mix > 2000000) {
    g_st[i].closing = 1; mlogv("stage music: %s %s closed (its player stopped)", g_album_name[g_st[i].album], g_track_name[g_st[i].track]); }
  int k = -1; for (int i = 0; i < MAXSTREAM; i++) if (!g_st[i].used) { k = i; break; }
  if (k < 0) { MUNLOCK(); dslog("[RAM-bound] [warning] stage music: %d streams already open, the game's music plays", MAXSTREAM); return; }
  Stream *s = &g_st[k]; int16_t *ring = s->ring;
  memset(s, 0, sizeof *s); s->ring = ring; s->player = player; s->album = a - 1; s->track = t; s->gl = s->gr = -1; s->t_start = now; s->used = 1;
  MUNLOCK();
  sceKernelSignalSema(g_dec_sema, 1);
  dslog("stage music: %s %s replaces the game's music (file id %d, %s decoder)", g_album_name[a - 1], g_track_name[t], file,
        f->status == ST_OK && f->hw > 0 && g_known[a - 1][t].E ? "hardware" : "CPU");
}
// -[evacBgmPlayer dealloc] (main thread)
void music_player_gone(void *player) {
  if (!g_mmx_ok) return;
  MLOCK();
  for (int i = 0; i < MAXSTREAM; i++) if (g_st[i].used && g_st[i].player == player && !g_st[i].closing) {
    Stream *s = &g_st[i];
    s->closing = 1;
    mlogv("stage music: %s %s closed (%u loops, %u underruns)", g_album_name[s->album], g_track_name[s->track], s->loops, s->underruns);
  }
  MUNLOCK();
  sceKernelSignalSema(g_dec_sema, 1);
}

static void ring_put(Stream *s, const int16_t *p, uint32_t n) {
  uint32_t w = s->rw & (RING - 1), k = RING - w < n ? RING - w : n;
  memcpy(s->ring + w * 2, p, k * 4); if (n > k) memcpy(s->ring, p + k * 2, (n - k) * 4);
  __sync_synchronize(); s->rw += n;
}
static int dr_open(Stream *s) {
  Found *f = &g_found[s->album][s->track];
  s->mp3 = malloc(sizeof(drmp3));
  if (!s->mp3 || !drmp3_init(s->mp3, mf_read, mf_seek, mf_tell, NULL, &s->mf, NULL)) { free(s->mp3); s->mp3 = NULL; return 0; }
  if (f->status == ST_OK && f->npts) { drmp3_bind_seek_table(s->mp3, f->npts, f->pts); s->bound = 1; }
  return 1;
}
static int st_open(Stream *s) {
  Found *f = &g_found[s->album][s->track];
  if (!mf_open(&s->mf, f->path)) return 0;
  s->S = g_known[s->album][s->track].S; s->E = g_known[s->album][s->track].E;
  s->loop = !s->E ? -1 : f->status != ST_BAD;   // E = 0: played once
  if (f->status == ST_OK && f->hw > 0 && s->loop > 0 && hw_open(&s->hw, &s->mf, f->a0, f->a1)) {
    if (hw_read(&s->hw, f->hw_d, NULL) == (uint32_t)f->hw_d) { s->use_hw = 1; return 1; }   // the raw stream starts hw_d samples earlier
    hw_close(&s->hw);
  }
  if (!dr_open(s)) { mf_close(&s->mf); return 0; }
  return 1;
}
static void st_free(Stream *s) {
  if (s->use_hw) hw_close(&s->hw);
  if (s->mp3) { drmp3_uninit(s->mp3); free(s->mp3); s->mp3 = NULL; }
  mf_close(&s->mf);
}
// the hardware decoder failed: on with dr_mp3 from the same sample
static int st_to_cpu(Stream *s) {
  dslog("[CPU-bound] [warning] stage music: %s %s: hardware decoder failed, continuing with the CPU decoder [CPU-bound: software decoding]",
        g_album_name[s->album], g_track_name[s->track]);
  hw_close(&s->hw); s->use_hw = 0;
  return dr_open(s) && drmp3_seek_to_pcm_frame(s->mp3, s->pos);
}
static uint32_t st_read(Stream *s, uint32_t n, int16_t *out) {
  if (s->use_hw) { uint32_t got = hw_read(&s->hw, n, out); if (got == n) return n; if (!st_to_cpu(s)) return got; return got + st_read(s, n - got, out + got * 2); }
  return drmp3_read_pcm_frames_s16(s->mp3, n, out);
}
static int st_seek_loop(Stream *s) {   // to S - XF
  if (s->use_hw) {
    Found *f = &g_found[s->album][s->track]; uint32_t R = s->S - XF + f->hw_d, j = R / 1152;
    if (hw_seek(&s->hw, f->hw_j, f->hw_off, j - f->hw_j, R - j * 1152)) return 1;
    s->pos = s->S - XF; return st_to_cpu(s);
  }
  return drmp3_seek_to_pcm_frame(s->mp3, s->S - XF);
}
// decodes one piece into the ring; 0 at the end of a file that cannot continue
static int st_decode(Stream *s) {
  static int16_t a[CHUNK * 2], b[XF * 2];
  Found *f = &g_found[s->album][s->track];
  if (!s->use_hw && !s->bound && f->status == ST_OK && f->npts) { drmp3_bind_seek_table(s->mp3, f->npts, f->pts); s->bound = 1; }   // verified meanwhile
  if (s->loop > 0 && f->status == ST_BAD) s->loop = 0;
  uint32_t n = CHUNK;
  if (s->loop > 0 && s->pos == s->E - XF) {   // crossfade: E-XF..E fades out while S-XF..S fades in, then on from S
    if (st_read(s, XF, a) != XF || !st_seek_loop(s) || st_read(s, XF, b) != XF) {
      dslog("[warning] stage music: loop of %s %s failed, it repeats whole", g_album_name[s->album], g_track_name[s->track]);
      if (s->use_hw) st_to_cpu(s);
      s->loop = 0; if (s->mp3) drmp3_seek_to_pcm_frame(s->mp3, 0); s->pos = 0; return s->mp3 != NULL;
    }
    for (int i = 0; i < XF; i++) { int g = (i * 65536) / XF;
      for (int c = 0; c < 2; c++) a[i * 2 + c] = (int16_t)((a[i * 2 + c] * (65536 - g) + b[i * 2 + c] * g) >> 16); }
    ring_put(s, a, XF); s->pos = s->S; s->loops++; return 1;
  }
  if (s->loop > 0 && s->pos < s->E - XF && s->pos + n > s->E - XF) n = s->E - XF - s->pos;
  uint32_t got = st_read(s, n, a);
  if (got) { ring_put(s, a, got); s->pos += got; }
  if (got < n) {
    if (s->loop < 0) { s->eof = 1; return 1; }   // once: done
    if (s->use_hw && !st_to_cpu(s)) return 0;
    if (!s->mp3 || !drmp3_seek_to_pcm_frame(s->mp3, 0)) return 0;   // end of the file: from the start (the whole file loops)
    s->pos = 0; s->loops++;
  }
  return 1;
}
static int dec_thread(SceSize n, void *p) {
  uint64_t busy = 0, win0 = sceKernelGetProcessTimeWide(), io0 = 0;
  SceKernelThreadInfo ti; ti.size = sizeof ti; uint64_t run0 = sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) == 0 ? ti.runClocks : 0;
  for (;;) {
    sceKernelWaitSema(g_dec_sema, 1, &(SceUInt){5000});   // every 5 ms, or at once when a stream opens or closes
    for (int i = 0; i < MAXSTREAM; i++) {
      Stream *s = &g_st[i];
      if (!s->used) continue;
      if (s->closing) { MLOCK(); st_free(s); s->used = 0; MUNLOCK(); continue; }
      if (s->failed) continue;
      uint64_t io_b = s->mf.io_us;
      if (!s->mp3 && !s->use_hw && !st_open(s)) { s->failed = 1; dslog("[warning] stage music: cannot decode %s, the game's music plays", g_found[s->album][s->track].path); continue; }
      if (!s->t_open) s->t_open = sceKernelGetProcessTimeWide();
      int k = 0;
      // (the stream may sound as soon as READY_FRAMES are decoded, not after the whole ring is full: test4 filled the
      // 1.5 s ring before letting a new track sound, most of its start delay)
      while (!s->eof && RING - (s->rw - s->rr) >= CHUNK + XF) {
        if (!st_decode(s)) { s->failed = 1; break; }
        k++;
        if (!s->ready && s->rw - s->rr >= READY_FRAMES) { s->t_ready = sceKernelGetProcessTimeWide(); s->ready = 1; }
      }
      if (!s->ready && (s->failed || s->eof)) { s->t_ready = sceKernelGetProcessTimeWide(); s->ready = 1; }
      if (k) busy = 1;
      io0 += s->mf.io_us - io_b;
    }
    uint64_t now = sceKernelGetProcessTimeWide();
    if (now - win0 >= 5000000) {   // every 5 s: decoding cost per 16.7 ms frame (counts in the 1 ms audio budget)
      // CPU time of this thread only (test2 measured wall time, which also counted the mixer running on the same core)
      ti.size = sizeof ti; uint64_t run = sceKernelGetThreadInfo(sceKernelGetThreadId(), &ti) == 0 ? ti.runClocks : run0;
      float frames = (now - win0) / 16667.0f, ms = (run - run0) / 1000.0f / frames, io = io0 / 1000.0f / frames;
      run0 = run;
      if (busy && (DS_VERBOSE || TEST_BUILD || ms > 1.0f))
        dslog("%s stage music: MP3 decoding %.3f ms per 16.7 ms frame (CPU time of the decoder on core 2), memory card reads %.3f ms%s", ms > 1.0f ? "[CPU-bound]" : "[OK]", ms, io,
              ms > 1.0f ? " [CPU-bound: MP3 decoding too slow for the 1 ms audio budget]" : "");
      busy = io0 = 0; win0 = now;
    }
  }
  return 0;
}

// adds n output frames of a stream to acc with gains ramping from (s->gl, s->gr) to (gl, gr); Q15 integers only.
// (no auto-vectorisation: GCC turned this loop into NEON code that moves every sample through the stack between the
// integer and NEON registers, which stalls the Cortex-A9; plain integer code is faster here. test2: the mixer went from
// 0.07 to 0.40 ms per frame with the float / vectorised loop)
__attribute__((optimize("no-tree-vectorize"))) static void mix_stream(Stream *s, int32_t *acc, int n, uint32_t out_rate, int32_t gl, int32_t gr) {
  uint32_t step = (44100u << 16) / out_rate;   // 16.16 frames of the stream per output frame
  int32_t dl = (gl - s->gl) / n, dr = (gr - s->gr) / n, l = s->gl, r = s->gr;
  uint32_t avail = s->rw - s->rr, need = ((s->frac + step * (uint32_t)n) >> 16) + 2;
  int nn = n;
  if (avail < need) {
    if (s->eof) nn = avail > 2 ? (int)((((uint64_t)(avail - 2) << 16) - s->frac) / step) : 0;   // once: the last frames, then silence
    if (nn > n) nn = n; if (nn < 0) nn = 0;
    if (!s->eof) { s->underruns++; nn = 0; if (s->underruns < 4 || s->underruns % 100 == 0) dslog("[CPU-bound] stage music: decoder late (%u underruns) [CPU-bound: decoding thread starved on core 2, or memory card too slow]", s->underruns); }
    else if (!nn) s->rr = s->rw;   // finished
  }
  uint32_t fr = s->frac, base = s->rr; const int16_t *ring = s->ring;
  for (int i = 0; i < nn; i++) {
    uint32_t f = base + (fr >> 16); int x = fr & 0xffff;
    const int16_t *p0 = ring + (f & (RING - 1)) * 2, *p1 = ring + ((f + 1) & (RING - 1)) * 2;
    int sl = p0[0] + (((p1[0] - p0[0]) * x) >> 16), sr = p0[1] + (((p1[1] - p0[1]) * x) >> 16);
    acc[i * 2] += (sl * l) >> 15; acc[i * 2 + 1] += (sr * r) >> 15;
    l += dl; r += dr; fr += step;
  }
  if (nn) { s->rr = base + (fr >> 16); s->frac = fr & 0xffff; }
  s->gl = gl; s->gr = gr;
}

// Mixer (audio.c, core 2): for the unit of a replaced player, n frames of our stream at out_rate are added to acc.
// Returns 1 if this player is replaced (the samples of its own render callback must not be mixed), 0 otherwise.
int music_mix(void *player, int32_t *acc, int n, uint32_t out_rate) {
  if (!g_mmx_ok || !player) return 0;
  MLOCK();
  Stream *s = NULL; for (int i = 0; i < MAXSTREAM; i++) if (g_st[i].used && !g_st[i].closing && g_st[i].player == player) { s = &g_st[i]; break; }
  if (!s || s->failed) { MUNLOCK(); return 0; }
  const uint8_t *o = player;
  s->last_mix = sceKernelGetProcessTimeWide(); s->started = 1;   // the unit is running (paused or not)
  if (!s->t_unit) s->t_unit = s->last_mix;
  if (o[0x11] || !s->ready) { MUNLOCK(); return 1; }
  if (!s->t_logged) { s->t_logged = 1;   // start of a track: when the game started its unit and when ours could sound (ms after the game asked)
    mlogv("stage music: %s %s start: file open %.0f ms, ready %.0f ms, game's unit %.0f ms, first sound %.0f ms", g_album_name[s->album], g_track_name[s->track],
          (s->t_open - s->t_start) / 1000.0, (s->t_ready - s->t_start) / 1000.0, (s->t_unit - s->t_start) / 1000.0, (s->last_mix - s->t_start) / 1000.0); }   // isPause (as the game's callback: silence, no advance) / not decoded yet
  float vol, pan; memcpy(&vol, o + 0x2c, 4); memcpy(&pan, o + 0x30, 4);
  float fl = vol * cosf(pan * 1.5707963f), fr_ = vol * sinf(pan * 1.5707963f);   // as the game's callback (game+0x1a3f0)
  int32_t gl = (int32_t)(fl * 32768.0f), gr = (int32_t)(fr_ * 32768.0f);
  if (gl > 65536) gl = 65536; if (gr > 65536) gr = 65536; if (gl < 0) gl = 0; if (gr < 0) gr = 0;
  if (s->gl < 0) { s->gl = gl; s->gr = gr; mlogv("stage music: player volume %.2f, pan %.2f", vol, pan); }
  mix_stream(s, acc, n, out_rate, gl, gr);
  int room = RING - (s->rw - s->rr) >= RING / 4 && !s->eof;
  if (s->loop < 0 && s->eof && s->rr == s->rw && !s->end_logged++) mlogv("stage music: %s %s: the MP3 ended after %.1f s (the game's player still runs)",
                                                   g_album_name[s->album], g_track_name[s->track], (s->last_mix - s->t_start) / 1e6);
  MUNLOCK();
  if (room) sceKernelSignalSema(g_dec_sema, 1);
  return 1;
}
void music_init(void) {
  sceKernelCreateLwMutex(&g_mmx, "music", 2, 0, NULL); g_mmx_ok = 1;
  for (int i = 0; i < MAXSTREAM; i++) g_st[i].ring = malloc(RING * 4);
  g_dec_sema = sceKernelCreateSema("music", 0, 0, 1, NULL);
  // decoder: core 2 with the mixer (higher priority) and below it; the file check: core 1, low priority
  // (1.1 test1: the file check had priority default + 0x20, outside the range the Vita accepts: the thread was never
  // created and no file was found. Now default + 0x10, as the bezel decoder on the same core; failures are logged.)
  SceUID t = sceKernelCreateThread("mh_music_dec", dec_thread, 0x10000100 - 0x08, 0x20000, 0, 0x40000 /* core 2 */, NULL);
  int rt = t >= 0 ? sceKernelStartThread(t, 0, NULL) : t;
  SceUID v = sceKernelCreateThread("mh_music_scan", scan_thread, 0x10000100 + 0x10, 0x10000, 0, 0x20000 /* core 1 */, NULL);
  int rv = v >= 0 ? sceKernelStartThread(v, 0, NULL) : v;
  if (rt < 0 || rv < 0) dslog("[CPU-bound] [error] stage music: thread not started (decoder %08x, file check %08x) [CPU-bound: thread creation failed]", rt, rv);
  dslog("stage music: %s NEON, %d KiB of ring buffers", DRMP3_HAVE_SIMD ? "with" : "WITHOUT", MAXSTREAM * RING * 4 / 1024);
}
