/* Picture subtitles drawn by the app: see picsubs.h.
   Light: only the chosen track, only while it is on; one decoder; one picture decoded at a time (the showing one), at
   most 16 rectangles and 8 MB of RGBA (libsbdts refuses more); nothing kept between films.
   Predictable: the picture showing at t is the one in the latest packet starting at or before t, decoded from the last
   packet that holds everything it builds on (PGS: an epoch start or acquisition point; DVB: a mode change or
   acquisition point; VobSub: each packet alone), with a fresh decoder each time, so what shows never depends on what
   was shown before; it shows from its start to its own end (the file's block duration, else the codec's) or the next
   packet's start, whichever comes first. A seek, a track change or a reload makes a new generation: a picture of an
   older one is never shown.
   Bulletproof: a bad packet is skipped and said once ("[subs] picture: ..."); three in a row and the track gives up
   (picsubs_failed); the decoder's input was fuzzed (tests/picsubs). */
#include "core/picsubs.h"
#include "core/sbdts.h"
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ---- built-in HDMV PGS (S_HDMV/PGS) decoder ---------------------------------------------- */
#define PGS_MAX_PAL 16
#define PGS_MAX_OBJ 64
#define PGS_MAX_RLE (4 << 20)

typedef struct {
  int used;
  uint8_t id;
  uint8_t rgba[256][4];
} PgsPal;

typedef struct {
  int used;
  uint16_t id;
  int w, h, ready;
  uint8_t *rle;
  size_t rleLen, rleCap;
} PgsObj;

typedef struct {
  uint16_t objId;
  int x, y;
  int cropped;
  int cx, cy, cw, ch;
} PgsComp;

typedef struct {
  int cw, ch;
  int hasPcs;
  uint8_t palId;
  int nComp;
  PgsComp comp[SBD_SUB_MAXR];
  PgsPal pals[PGS_MAX_PAL];
  PgsObj objs[PGS_MAX_OBJ];
} PgsDec;

static uint16_t pgs_u16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t pgs_u24(const uint8_t *p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }
static uint8_t  pgs_clamp(float v) { return v <= 0.f ? 0 : v >= 255.f ? 255 : (uint8_t)(v + 0.5f); }

static void pgs_reset_epoch(PgsDec *d) {
  for (int i = 0; i < PGS_MAX_OBJ; i++) {
    free(d->objs[i].rle);
    memset(&d->objs[i], 0, sizeof d->objs[i]);
  }
  memset(d->pals, 0, sizeof d->pals);
  d->nComp = 0;
  d->hasPcs = 0;
}

static PgsPal *pgs_find_pal(PgsDec *d, uint8_t id, int create) {
  int freeSlot = -1;
  for (int i = 0; i < PGS_MAX_PAL; i++) {
    if (d->pals[i].used && d->pals[i].id == id) return &d->pals[i];
    if (!d->pals[i].used && freeSlot < 0) freeSlot = i;
  }
  if (!create || freeSlot < 0) return NULL;
  PgsPal *p = &d->pals[freeSlot];
  memset(p, 0, sizeof *p);
  p->used = 1;
  p->id = id;
  return p;
}

static PgsObj *pgs_find_obj(PgsDec *d, uint16_t id, int create) {
  int freeSlot = -1;
  for (int i = 0; i < PGS_MAX_OBJ; i++) {
    if (d->objs[i].used && d->objs[i].id == id) return &d->objs[i];
    if (!d->objs[i].used && freeSlot < 0) freeSlot = i;
  }
  if (!create || freeSlot < 0) return NULL;
  PgsObj *o = &d->objs[freeSlot];
  memset(o, 0, sizeof *o);
  o->used = 1;
  o->id = id;
  return o;
}

static void pgs_parse_pcs(PgsDec *d, const uint8_t *p, long sz) {
  if (sz < 11) return;
  int vw = pgs_u16(p);
  int vh = pgs_u16(p + 2);
  uint8_t state = p[7];
  uint8_t palId = p[9];
  uint8_t nComp = p[10];
  if (state == 0x80) pgs_reset_epoch(d);
  if (vw > 0 && vw <= 4096) d->cw = vw;
  if (vh > 0 && vh <= 4096) d->ch = vh;
  d->palId = palId;
  d->nComp = 0;
  d->hasPcs = 1;
  long pos = 11;
  for (int i = 0; i < nComp && pos + 8 <= sz; i++) {
    uint16_t oid = pgs_u16(p + pos);
    uint8_t cropFlag = p[pos + 3];
    int x = pgs_u16(p + pos + 4);
    int y = pgs_u16(p + pos + 6);
    pos += 8;
    int cropped = (cropFlag & 0x40) != 0;
    int cx = 0, cy = 0, cw = 0, ch = 0;
    if (cropped) {
      if (pos + 8 > sz) break;
      cx = pgs_u16(p + pos);
      cy = pgs_u16(p + pos + 2);
      cw = pgs_u16(p + pos + 4);
      ch = pgs_u16(p + pos + 6);
      pos += 8;
    }
    if (d->nComp < SBD_SUB_MAXR) {
      PgsComp *c = &d->comp[d->nComp++];
      c->objId = oid; c->x = x; c->y = y;
      c->cropped = cropped; c->cx = cx; c->cy = cy; c->cw = cw; c->ch = ch;
    }
  }
}

static void pgs_parse_pds(PgsDec *d, const uint8_t *p, long sz) {
  if (sz < 2) return;
  PgsPal *pal = pgs_find_pal(d, p[0], 1);
  if (!pal) return;
  int sd = d->cw > 0 && d->cw < 1280;
  for (long i = 2; i + 5 <= sz; i += 5) {
    uint8_t id = p[i];
    float yf = (p[i + 1] - 16) * (255.0f / 219.0f);
    float vf = (p[i + 2] - 128) * (255.0f / 224.0f); /* Cr */
    float uf = (p[i + 3] - 128) * (255.0f / 224.0f); /* Cb */
    uint8_t a = p[i + 4];
    float r, g, b;
    if (sd) {
      r = yf + 1.4020f * vf;
      g = yf - 0.3441f * uf - 0.7141f * vf;
      b = yf + 1.7720f * uf;
    } else {
      r = yf + 1.5748f * vf;
      g = yf - 0.1873f * uf - 0.4681f * vf;
      b = yf + 1.8556f * uf;
    }
    pal->rgba[id][0] = pgs_clamp(r);
    pal->rgba[id][1] = pgs_clamp(g);
    pal->rgba[id][2] = pgs_clamp(b);
    pal->rgba[id][3] = a;
  }
}

static void pgs_parse_ods(PgsDec *d, const uint8_t *p, long sz) {
  if (sz < 4) return;
  uint16_t oid = pgs_u16(p);
  uint8_t seq = p[3];
  PgsObj *o = pgs_find_obj(d, oid, 1);
  if (!o) return;
  const uint8_t *chunk = NULL;
  size_t clen = 0;
  if (seq & 0x80) { /* First in sequence */
    if (sz < 11) return;
    (void)pgs_u24(p + 4);
    int w = pgs_u16(p + 7), h = pgs_u16(p + 9);
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return;
    o->w = w; o->h = h; o->rleLen = 0; o->ready = 0;
    chunk = p + 11; clen = (size_t)(sz - 11);
  } else {
    chunk = p + 4; clen = (size_t)(sz - 4);
  }
  if (clen > 0 && o->rleLen + clen <= PGS_MAX_RLE) {
    if (o->rleLen + clen > o->rleCap) {
      size_t nc = o->rleCap ? o->rleCap * 2 : 4096;
      while (nc < o->rleLen + clen) nc *= 2;
      if (nc > PGS_MAX_RLE) nc = PGS_MAX_RLE;
      uint8_t *nb = realloc(o->rle, nc);
      if (!nb) return;
      o->rle = nb; o->rleCap = nc;
    }
    memcpy(o->rle + o->rleLen, chunk, clen);
    o->rleLen += clen;
  }
  if (seq & 0x40) o->ready = 1;
}

static int pgs_all_ready(const PgsDec *d) {
  for (int i = 0; i < d->nComp; i++) {
    PgsObj *o = pgs_find_obj((PgsDec *)d, d->comp[i].objId, 0);
    if (!o || !o->ready) return 0;
  }
  return 1;
}

static void pgs_free_frame(sbd_sub_frame *f) {
  if (!f) return;
  for (int i = 0; i < f->n; i++) { free(f->r[i].rgba); f->r[i].rgba = NULL; }
  f->n = 0;
}

static int pgs_render(PgsDec *d, sbd_sub_frame *out) {
  memset(out, 0, sizeof *out);
  int cw = d->cw > 0 ? d->cw : 1920, ch = d->ch > 0 ? d->ch : 1080;
  if (cw > 4096 || ch > 4096) return -1;
  PgsPal *pal = pgs_find_pal(d, d->palId, 0);
  long bytes = 0;
  for (int c = 0; c < d->nComp; c++) {
    const PgsComp *cp = &d->comp[c];
    PgsObj *obj = pgs_find_obj(d, cp->objId, 0);
    if (!obj || !obj->ready || obj->w <= 0 || obj->h <= 0 || !pal) continue;
    int rx = 0, ry = 0, rw = obj->w, rh = obj->h;
    if (cp->cropped) {
      rx = cp->cx < 0 ? 0 : cp->cx;
      ry = cp->cy < 0 ? 0 : cp->cy;
      rw = cp->cw; rh = cp->ch;
      if (rx + rw > obj->w) rw = obj->w - rx;
      if (ry + rh > obj->h) rh = obj->h - ry;
    }
    if (rw <= 0 || rh <= 0 || cp->x < 0 || cp->y < 0 || cp->x + rw > 4096 || cp->y + rh > 4096) continue;
    long need = (long)rw * rh * 4;
    if (bytes + need > SBD_SUB_MAXBYTES) { pgs_free_frame(out); return -1; }
    uint8_t *px = calloc(1, (size_t)need);
    if (!px) { pgs_free_frame(out); return -1; }
    bytes += need;
    const uint8_t *rle = obj->rle;
    size_t rlen = obj->rleLen, pos = 0;
    int x = 0, y = 0;
    while (pos < rlen && y < obj->h) {
      uint8_t b = rle[pos++];
      if (b != 0) {
        if (x < obj->w && y >= ry && y < ry + rh && x >= rx && x < rx + rw) {
          uint8_t *dst = px + ((size_t)(y - ry) * rw + (x - rx)) * 4;
          memcpy(dst, pal->rgba[b], 4);
        }
        x++;
      } else {
        if (pos >= rlen) break;
        uint8_t fl = rle[pos++];
        int run = 0;
        uint8_t col = 0;
        switch (fl >> 6) {
          case 0:
            run = fl & 0x3F;
            if (run == 0) { y++; x = 0; continue; }
            break;
          case 1:
            if (pos >= rlen) { pos = rlen; break; }
            run = ((fl & 0x3F) << 8) | rle[pos++];
            break;
          case 2:
            if (pos >= rlen) { pos = rlen; break; }
            run = fl & 0x3F;
            col = rle[pos++];
            break;
          case 3:
            if (pos + 1 >= rlen) { pos = rlen; break; }
            run = ((fl & 0x3F) << 8) | rle[pos];
            pos++;
            col = rle[pos++];
            break;
        }
        if (pos > rlen) break;
        if (y >= ry && y < ry + rh && x < rx + rw && x + run > rx) {
          int x0 = x < rx ? rx : x;
          int x1 = x + run > rx + rw ? rx + rw : x + run;
          if (x1 > obj->w) x1 = obj->w;
          const uint8_t *rgba = pal->rgba[col];
          uint8_t *dst = px + ((size_t)(y - ry) * rw + (x0 - rx)) * 4;
          for (int k = x0; k < x1; k++, dst += 4) memcpy(dst, rgba, 4);
        }
        x += run;
      }
    }
    sbd_sub_rect *r = &out->r[out->n++];
    r->x = cp->x; r->y = cp->y; r->w = rw; r->h = rh; r->rgba = px;
    if (r->x + r->w > cw) cw = r->x + r->w;
    if (r->y + r->h > ch) ch = r->y + r->h;
  }
  out->cw = cw;
  out->ch = ch;
  out->start = 0;
  out->end = -1;
  return 1;
}

static int pgs_api_ver(void) { return SBD_SUB_VERSION; }
static void *pgs_open(const char *codecId, const unsigned char *extra, int extraLen) {
  (void)extra; (void)extraLen;
  if (!codecId || strcmp(codecId, "S_HDMV/PGS")) return NULL;
  PgsDec *d = calloc(1, sizeof *d);
  if (d) { d->cw = 1920; d->ch = 1080; }
  return d;
}
static void pgs_flush(void *h) { if (h) pgs_reset_epoch((PgsDec *)h); }
static void pgs_close(void *h) { if (h) { pgs_reset_epoch((PgsDec *)h); free(h); } }
static int pgs_decode(void *h, const unsigned char *data, int len, sbd_sub_frame *out) {
  PgsDec *d = h;
  memset(out, 0, sizeof *out);
  if (!d || !data || len <= 0 || len > (16 << 20)) return -1;
  long pos = 0;
  int sawEnd = 0, segs = 0;
  while (pos + 3 <= len) {
    uint8_t ty = data[pos];
    uint16_t sz = pgs_u16(data + pos + 1);
    pos += 3;
    if (pos + sz > len) return -1;
    const uint8_t *p = data + pos;
    pos += sz;
    segs++;
    switch (ty) {
      case 0x16: pgs_parse_pcs(d, p, sz); break;
      case 0x14: pgs_parse_pds(d, p, sz); break;
      case 0x15: pgs_parse_ods(d, p, sz); break;
      case 0x17: break;
      case 0x80: sawEnd = 1; break;
      default: break;
    }
    if (sawEnd && d->hasPcs) {
      d->hasPcs = 0;
      return pgs_render(d, out);
    }
  }
  if (!segs) return -1;
  if (d->hasPcs && (d->nComp == 0 || pgs_all_ready(d))) {
    d->hasPcs = 0;
    return pgs_render(d, out);
  }
  return 0;
}

static const sbd_sub_api BUILTIN_PGS_API = {
  pgs_api_ver, pgs_open, pgs_decode, pgs_free_frame, pgs_flush, pgs_close
};

/* ---- the library ---- */
static const sbd_sub_api *api; static volatile int apiKnown, hasExtApi;
static void load_once(void) {
  char *base = SDL_GetBasePath(), p[1200];
#ifdef __APPLE__
  snprintf(p, sizeof p, "%slibsbdts.dylib", base ? base : "");
#else
  snprintf(p, sizeof p, "%slibsbdts.so", base ? base : "");
#endif
  SDL_free(base); void *h = NULL; const sbd_sub_api *(*get)(void) = NULL;
#ifdef __ANDROID__
  { static const char *const L[] = { "libsbprev.so", "libsbdts.so" }; /* (the first that has the decoders: a phone's previews library may, Android TV's converter does) */
    for (int i = 0; i < 2 && !get; i++) { void *x = dlopen(L[i], RTLD_NOW | RTLD_LOCAL); if (!x) continue; get = (const sbd_sub_api *(*)(void))dlsym(x, "sbd_sub_get"); if (get) h = x; else dlclose(x); } }
#endif
  if (!h) h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
  if (h) {
    if (!get) get = (const sbd_sub_api *(*)(void))dlsym(h, "sbd_sub_get");
    const sbd_sub_api *a = get ? get() : NULL;
    if (a && a->api() == SBD_SUB_VERSION) {
      api = a; hasExtApi = 1;
      fprintf(stderr, "[subs] picture: decoders ready (PGS, VobSub, DVB)\n");
      return;
    }
  }
  api = &BUILTIN_PGS_API;
  hasExtApi = 0;
  fprintf(stderr, "[subs] picture: built-in PGS decoder ready\n");
}
static void *load_bg(void *x) { (void)x; { const char *d = getenv("SB_PICSUBS_DELAY"); if (d) SDL_Delay((unsigned)atoi(d)); } /* (development: a slow TV's load, in ms) */ static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, load_once); apiKnown = 1; return NULL; }
int picsubs_available(void) { static int asked; if (!asked) { asked = 1; pthread_t t; if (!pthread_create(&t, NULL, load_bg, NULL)) pthread_detach(t); } return apiKnown && api; }
int picsubs_known(void) { picsubs_available(); return apiKnown; }
int picsubs_supports(const char *c) {
  if (!c) return 0;
  if (!strcmp(c, "S_HDMV/PGS") || !strcmp(c, "PGS")) return 1;
  if (hasExtApi && (!strcmp(c, "S_VOBSUB") || !strcmp(c, "VobSub") || !strcmp(c, "S_DVBSUB") || !strcmp(c, "DVB"))) return 1;
  return 0;
}
int picsubs_codec_ok(const char *c) { return c && (!strcmp(c, "S_HDMV/PGS") || ((!apiKnown || hasExtApi) && (!strcmp(c, "S_VOBSUB") || !strcmp(c, "S_DVBSUB")))); }

/* ---- where a chain starts ---- */
enum { K_PGS = 1, K_VOB, K_DVB };
static int pgs_start(const unsigned char *b, long n) { /* the presentation segment's state: epoch start (0x80) or acquisition point (0x40) */
  for (long i = 0; i + 3 <= n; ) { long sz = (long)(b[i + 1] << 8 | b[i + 2]); if (b[i] == 0x16) return sz >= 11 && i + 3 + 11 <= n && (b[i + 3 + 7] & 0xC0) != 0; i += 3 + sz; } return 0; }
static int dvb_start(const unsigned char *b, long n) { /* a page composition whose state is acquisition point (1) or mode change (2) */
  long i = n > 2 && b[0] == 0x20 && b[1] == 0x00 ? 2 : 0;
  while (i + 6 <= n && b[i] == 0x0F) { int ty = b[i + 1]; long len = (long)(b[i + 4] << 8 | b[i + 5]); if (ty == 0x10 && len >= 2 && i + 6 + 2 <= n) { int st = (b[i + 7] >> 2) & 3; return st == 1 || st == 2; } i += 6 + len; }
  return 0; }
static int starts(int kind, const unsigned char *b, long n) { return kind == K_VOB ? 1 : kind == K_PGS ? pgs_start(b, n) : dvb_start(b, n); }

/* ---- the one running ---- */
typedef struct Run {
  pthread_mutex_t mu; pthread_cond_t cv; int stop, refs;
  PicSrc src; void *ud; MkvSession *m; int n, kind; char codec[16]; unsigned char *priv; long privLen;
  double t; unsigned gen; int wake;                 /* the main thread's: the time, the generation (a seek), a nudge */
  PicFrame *pend; int failed, failSaid;             /* the thread's: the newest picture (taken by the main thread) */
} Run;
static Run *cur; static PicFrame *shown; static unsigned genMain, lastId; static double lastT = -1;
static void frame_free(PicFrame *f) { if (!f) return; for (int i = 0; i < f->n; i++) free(f->r[i].rgba); free(f); }
static void run_drop(Run *r) { pthread_mutex_lock(&r->mu); int last = --r->refs == 0; pthread_mutex_unlock(&r->mu); if (!last) return;
  if (r->m) mkv_release(r->m); frame_free(r->pend); free(r->priv); pthread_mutex_destroy(&r->mu); pthread_cond_destroy(&r->cv); free(r); }
static int mkv_src(void *ud, double t, MkvPic *out, int max, double *next, unsigned *ser) { Run *r = ud; return mkv_pic_at(r->m, r->n, t, out, max, next, ser); }

#define CHAIN 32
static void *run_thread(void *x) {
  Run *r = x; void *dec = NULL; unsigned curSer = 0, curGen = ~0u; int bad = 0; double curNext = -2; PicFrame *mine = NULL; /* (mine: the showing picture's description, its end updated as the next packet becomes known) */
  for (int i = 0; i < 50 && !apiKnown; i++) SDL_Delay(100);
  if (api) dec = api->open(r->codec, r->priv, (int)r->privLen);
  if (!dec) { fprintf(stderr, "[subs] picture: no decoder for %s\n", r->codec); pthread_mutex_lock(&r->mu); r->failed = 1; pthread_mutex_unlock(&r->mu); goto out; }
  for (;;) {
    pthread_mutex_lock(&r->mu);
    if (!r->stop && !r->wake) { struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 250 * 1000000L; if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; } pthread_cond_timedwait(&r->cv, &r->mu, &ts); } /* (four looks a second: a packet read meanwhile shows) */
    int stop = r->stop; double t = r->t; unsigned gen = r->gen; r->wake = 0; pthread_mutex_unlock(&r->mu);
    if (stop) break;
    if (bad >= 3) continue;
    double next = -1; unsigned ser = 0; r->src(r->ud, t, NULL, 0, &next, &ser);
    if (ser == curSer && gen == curGen) { /* the same picture: only its end may be known now */
      if (next != curNext && mine) { curNext = next; double e = mine->e; if (next > 0 && next < e) e = next; if (e != mine->e) { mine->e = e; PicFrame *c = calloc(1, sizeof *c); if (c) { c->id = mine->id; c->gen = mine->gen; c->s = mine->s; c->e = e; c->n = -1; /* (an end-only update: n -1 marks it) */ pthread_mutex_lock(&r->mu); frame_free(r->pend); r->pend = c; pthread_mutex_unlock(&r->mu); } } }
      continue; }
    curSer = ser; curGen = gen; curNext = next; free(mine); mine = NULL;
    PicFrame *f = calloc(1, sizeof *f); if (!f) continue; f->id = __atomic_add_fetch(&lastId, 1, __ATOMIC_RELAXED); f->gen = gen; f->s = 1e18; f->e = 1e18; /* (nothing showing: an empty picture of this generation) */
    if (ser) {
      MkvPic pk[CHAIN]; int k = r->src(r->ud, t, pk, CHAIN, &next, &ser), from = 0;
      for (int i = k - 1; i >= 0; i--) if (starts(r->kind, pk[i].d, pk[i].len)) { from = i; break; }
      api->flush(dec); sbd_sub_frame out; int got = 0, okLast = 0; memset(&out, 0, sizeof out);
      for (int i = from; i < k; i++) { sbd_sub_frame o; int rr = api->decode(dec, pk[i].d, (int)pk[i].len, &o);
        if (i == k - 1) okLast = rr > 0; /* (every block is a whole display set: one that leaves no picture, not even a clear, is bad) */
        if (rr > 0) { api->free_frame(&out); out = o; got = i == k - 1; } }
      if (k > 0) {
        if (!okLast) { bad++; if (!r->failSaid) { r->failSaid = 1; fprintf(stderr, "[subs] picture: a %s packet of %ld bytes at %.2f s could not be decoded (skipped)\n", r->codec, pk[k - 1].len, pk[k - 1].s); }
          if (bad >= 3) { fprintf(stderr, "[subs] picture: three packets in a row could not be decoded: the track gives up\n"); pthread_mutex_lock(&r->mu); r->failed = 1; pthread_mutex_unlock(&r->mu); } }
        else bad = 0;
        const MkvPic *p = &pk[k - 1]; f->s = p->s + (got ? out.start : 0);
        double e = p->e > p->s ? p->e : got && out.end > 0 ? p->s + out.end : 1e18; if (next > 0 && next < e) e = next; f->e = e;
        if (got) { f->cw = out.cw; f->ch = out.ch; for (int i = 0; i < out.n && i < PIC_MAXR; i++) { f->r[i].x = out.r[i].x; f->r[i].y = out.r[i].y; f->r[i].w = out.r[i].w; f->r[i].h = out.r[i].h; f->r[i].rgba = out.r[i].rgba; out.r[i].rgba = NULL; f->n++; } } }
      api->free_frame(&out); for (int i = 0; i < k; i++) free(pk[i].d); }
    mine = calloc(1, sizeof *mine); if (mine) { mine->id = f->id; mine->gen = f->gen; mine->s = f->s; mine->e = f->e; }
    pthread_mutex_lock(&r->mu); frame_free(r->pend); r->pend = f; /* (an older picture never taken: dropped, never stacked) */ pthread_mutex_unlock(&r->mu); }
out:
  free(mine); if (dec) api->close(dec); run_drop(r); return NULL; }

static void start_run(Run *r, const char *codec, const unsigned char *priv, long privLen) {
  picsubs_close(); snprintf(r->codec, sizeof r->codec, "%s", codec); r->kind = !strcmp(codec, "S_HDMV/PGS") ? K_PGS : !strcmp(codec, "S_VOBSUB") ? K_VOB : K_DVB;
  if (priv && privLen > 0 && privLen < (1 << 20) && (r->priv = malloc((size_t)privLen))) { memcpy(r->priv, priv, (size_t)privLen); r->privLen = privLen; }
  pthread_mutex_init(&r->mu, NULL); pthread_cond_init(&r->cv, NULL); r->refs = 2; r->gen = ++genMain; r->t = lastT >= 0 ? lastT : 0;
  pthread_t th; if (pthread_create(&th, NULL, run_thread, r)) { r->refs = 1; run_drop(r); return; } pthread_detach(th); cur = r;
  fprintf(stderr, "[subs] picture: %s drawn here\n", codec); }
void picsubs_open(MkvSession *m, int n, const char *codec, const unsigned char *priv, long privLen) {
  if (!m || !picsubs_codec_ok(codec)) return; Run *r = calloc(1, sizeof *r); if (!r) return; r->m = m; mkv_retain(m); r->n = n; r->src = mkv_src; r->ud = r; start_run(r, codec, priv, privLen); }
void picsubs_open_src(PicSrc src, void *ud, const char *codec, const unsigned char *priv, long privLen) {
  if (!src || !picsubs_codec_ok(codec)) return; Run *r = calloc(1, sizeof *r); if (!r) return; r->src = src; r->ud = ud; start_run(r, codec, priv, privLen); }
void picsubs_close(void) { frame_free(shown); shown = NULL; Run *r = cur; cur = NULL; if (!r) return; pthread_mutex_lock(&r->mu); r->stop = 1; pthread_cond_signal(&r->cv); pthread_mutex_unlock(&r->mu); run_drop(r); }
int picsubs_on(void) { return cur != NULL; }
static void bump(Run *r, double t) { pthread_mutex_lock(&r->mu); r->t = t; r->gen = genMain; r->wake = 1; pthread_cond_signal(&r->cv); pthread_mutex_unlock(&r->mu); }
void picsubs_reset(void) { genMain++; frame_free(shown); shown = NULL; if (cur) bump(cur, lastT >= 0 ? lastT : 0); }
void picsubs_tick(double t) {
  Run *r = cur; if (!r || !(t >= 0)) return; int jump = lastT >= 0 && (t < lastT - 0.3 || t > lastT + 1.5); lastT = t; /* (a seek: back at all, or ahead more than a frame's worth) */
  if (jump) { genMain++; frame_free(shown); shown = NULL; }
  pthread_mutex_lock(&r->mu); int moved = r->t != t || r->gen != genMain; r->t = t; r->gen = genMain; if (moved && (jump || !shown || t >= shown->e || t < shown->s)) { r->wake = 1; pthread_cond_signal(&r->cv); } pthread_mutex_unlock(&r->mu); }
const PicFrame *picsubs_frame(double t) {
  Run *r = cur; if (!r) return NULL;
  pthread_mutex_lock(&r->mu); PicFrame *p = r->pend; r->pend = NULL; pthread_mutex_unlock(&r->mu);
  if (p && p->gen != genMain) { if (p->n < 0) free(p); else frame_free(p); p = NULL; } /* (made before a seek or a reset: never shown) */
  if (p) { if (p->n < 0) { if (shown && shown->id == p->id) shown->e = p->e; free(p); } else { frame_free(shown); shown = p; } }
  return shown && shown->n > 0 && t >= shown->s && t < shown->e ? shown : NULL; }
int picsubs_failed(void) { Run *r = cur; if (!r) return 0; pthread_mutex_lock(&r->mu); int f = r->failed == 1; if (f) r->failed = 2; pthread_mutex_unlock(&r->mu); return f; }
