/* The Library: displays the user's Jellyfin libraries on the rail (Movies, TV Shows, Anime, etc.,
   plus Favorites), and opens each library into a 5-column poster grid with sorting and pagination. */
#include "screens/board.h"
#include "screens/btrailer.h"
#include "screens/lib.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/store.h"
#include "ui/shared.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include "core/hit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <stddef.h>

#define MAX_TABS 12
#define NB_MAX (MAX_TABS + 1)
#define COLS 5
#define LW 300.0f
#define LH 450.0f
#define LSTEP 352.0f
#define LROWH 486.0f
#define GRID_X 62.0f
#define GRID_TOP 490.0f
#define ROW0_Y (GRID_TOP + 36)
#define RAIL_X 48.0f
#define RAIL_Y 410.0f

static const char *S_KEY[4] = { "added", "watched", "az", "year" };
static const char *S_LB[4] = { "Recently added", "Recently watched", "A\xe2\x80\x93Z", "Newest" };

typedef struct {
  char id[96], name[96], ctype[32];
  const char *icon;
  int isFav, total, loaded;
} LibTab;

typedef struct {
  Item it;
  int year, cw, done;
  double added, seen;
  float pct, left;
  char poster[512];
} LibIt;

typedef struct {
  int left;
  float pct;
  char meta[200], gen[200], bits[120], lft[80], desc[1024];
  int measured;
  float lftW;
  MetaParts mp;
} Facts;
#define FACTS_WORDS offsetof(Facts, measured)

typedef struct { Item it; int on; char logo[512]; Facts f; } Head;

static struct {
  Tween sortDot;
  int built;
  unsigned ver, viewsSig;
  char uid[128];
  LibTab tabs[MAX_TABS];
  int ntabs, nb;
  LibIt *all;
  int n, cap;
  int more, paging;
  unsigned reqTok;
  int zone; /* 0 the rail, 1 the grid */
  int tab, ri, idx;
  float lw[NB_MAX];
  char lbl[NB_MAX][96], cnt[MAX_TABS][16];
  Tween bx[NB_MAX], la[NB_MAX], bw[NB_MAX];
  Pill pc, ps, pf;
  Timer1 press;
  Nudge nudge;
  int laid;
  Tween gridY, fsc, osc;
  int fcur, fold;
  Timer1 ringPop, gridIn;
  Tween ringA;
  Head cur, prev;
  Facts fprev;
  Timer1 headIn, factsIn;
  char hLogo[512], wantId[SB_ID], shownId[SB_ID];
  int wantIdx, wantStage;
  double wantAt, logoDeadline, metaDeadline;
} L;

static int sort_key(void) {
  const char *s = store_get("libSort", "added");
  for (int i = 0; i < 4; i++) if (!strcmp(s, S_KEY[i])) return i;
  return 0;
}

static const LibIt *at(int i) {
  return i >= 0 && i < L.n ? &L.all[i] : NULL;
}

static void head_want(void);
static void rail_paint(int snap);
static void paint(void);

/* ---- tabs from Jellyfin Views ------------------------------------------------------------- */
static void load_tabs(void) {
  L.ntabs = 0;
  memset(L.tabs, 0, sizeof L.tabs);
  memset(L.cnt, 0, sizeof L.cnt);
  const cJSON *views = store_node("jfViews"), *v;
  if (cJSON_IsArray(views)) {
    cJSON_ArrayForEach(v, views) {
      if (L.ntabs >= MAX_TABS - 1) break;
      const char *id = js_str(v, "id", "");
      const char *nm = js_str(v, "name", "");
      const char *ct = js_str(v, "ctype", "");
      if (!*id || !*nm) continue;
      LibTab *t = &L.tabs[L.ntabs++];
      snprintf(t->id, sizeof t->id, "%s", id);
      snprintf(t->name, sizeof t->name, "%s", nm);
      snprintf(t->ctype, sizeof t->ctype, "%s", ct);
      t->icon = !strcmp(ct, "movies") ? "lib_movie"
              : !strcmp(ct, "tvshows") ? "lib_series"
              : !strcmp(ct, "boxsets") ? "lib_coll"
              : "lib_all";
      t->total = -1;
    }
  }
  LibTab *fav = &L.tabs[L.ntabs++];
  snprintf(fav->id, sizeof fav->id, "fav");
  snprintf(fav->name, sizeof fav->name, "%s", T("Favorites"));
  fav->icon = "lib_seen";
  fav->isFav = 1;
  fav->total = -1;

  L.nb = L.ntabs + 1;
  if (L.tab >= L.ntabs) L.tab = 0;
  if (L.ri >= L.nb) L.ri = L.tab;
  L.laid = 0;
}

/* ---- Favorites local load & sort ---------------------------------------------------------- */
static double iso_ms(const cJSON *v) {
  if (cJSON_IsNumber(v)) return v->valuedouble;
  if (cJSON_IsString(v) && v->valuestring) {
    struct tm tm;
    memset(&tm, 0, sizeof tm);
    int ms = 0;
    if (sscanf(v->valuestring, "%d-%d-%dT%d:%d:%d.%d",
               &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
               &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &ms) >= 6) {
      tm.tm_year -= 1900;
      tm.tm_mon -= 1;
      return (double)timegm(&tm) * 1000.0 + ms;
    }
  }
  return 0;
}

static int g_sk;
static int cmp_fav(const void *a, const void *b) {
  const LibIt *x = (const LibIt *)a, *y = (const LibIt *)b;
  if (g_sk == 2) return strcasecmp(x->it.name, y->it.name);
  if (g_sk == 3 && y->year != x->year) return y->year - x->year;
  if (g_sk == 1) {
    double d = y->seen - x->seen;
    if (d != 0) return d > 0 ? 1 : -1;
  }
  double d = y->added - x->added;
  return d > 0 ? 1 : d < 0 ? -1 : 0;
}

static void fill_lib_item(LibIt *o, const Item *it) {
  memset(o, 0, sizeof *o);
  o->it = *it;
  sb_poster_of(&o->it, o->poster, sizeof o->poster);
  CwInfo ci;
  o->cw = lib_cw_info(&o->it, &ci);
  if (o->cw) {
    o->pct = ci.pct;
    o->left = ci.leftMin;
    o->it.progress = ci.pct;
    o->it.left = ci.leftMin;
  } else if (o->it.cw) {
    o->cw = 1;
    o->pct = o->it.progress;
    o->left = o->it.left;
  }
  o->done = lib_item_watched(&o->it);
}

static void load_favorites(void) {
  free(L.all);
  L.all = NULL;
  L.n = L.cap = 0;
  L.more = L.paging = 0;

  cJSON *lib = store_node("lib");
  if (cJSON_IsObject(lib)) {
    int cap = cJSON_GetArraySize(lib);
    if (cap > 0) {
      L.cap = cap;
      L.all = calloc((size_t)L.cap, sizeof *L.all);
      const cJSON *x;
      cJSON_ArrayForEach(x, lib) {
        if (js_bool(x, "removed", 0) || !js_str(x, "name", "")[0]) continue;
        LibIt *o = &L.all[L.n++];
        Item *it = &o->it;
        const cJSON *st = js_obj(x, "state");
        snprintf(it->id, sizeof it->id, "%s", js_str(x, "_id", ""));
        snprintf(it->type, sizeof it->type, "%s", !strcmp(js_str(x, "type", ""), "series") ? "series" : "movie");
        snprintf(it->name, sizeof it->name, "%s", js_str(x, "name", ""));
        snprintf(it->poster, sizeof it->poster, "%s", js_str(x, "poster", ""));
        snprintf(it->background, sizeof it->background, "%s", js_str(x, "background", ""));
        snprintf(it->logo, sizeof it->logo, "%s", js_str(x, "logo", ""));
        const char *vid = js_str(st, "video_id", "");
        snprintf(it->videoId, sizeof it->videoId, "%s", *vid ? vid : it->id);
        o->year = atoi(js_str(x, "year", ""));
        o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_ctime"));
        if (!o->added) o->added = iso_ms(cJSON_GetObjectItemCaseSensitive(x, "_mtime"));
        o->seen = iso_ms(cJSON_GetObjectItemCaseSensitive(st, "lastWatched"));
        CwInfo ci;
        o->cw = lib_cw_info(it, &ci);
        if (o->cw) {
          o->pct = ci.pct;
          o->left = ci.leftMin;
          it->progress = ci.pct;
          it->left = ci.leftMin;
        }
        o->done = lib_item_watched(it);
        sb_poster_of(it, o->poster, sizeof o->poster);
      }
      g_sk = sort_key();
      if (L.n > 1) qsort(L.all, (size_t)L.n, sizeof *L.all, cmp_fav);
    }
  }
  L.tabs[L.tab].total = L.n;
  L.tabs[L.tab].loaded = 1;
  snprintf(L.cnt[L.tab], sizeof L.cnt[L.tab], "%d", L.n);
  if (L.idx >= L.n) L.idx = L.n ? L.n - 1 : 0;
  timer_start(&L.gridIn, 0.3f + 0.12f);
}

/* ---- Jellyfin library catalog loading & pagination ---------------------------------------- */
typedef struct {
  unsigned tok;
  int tab;
  int skip;
} LibReqCtx;

static void on_lib_page(ItemList *l, int more, void *ud) {
  LibReqCtx *ctx = ud;
  unsigned tok = ctx->tok;
  int tab = ctx->tab;
  int skip = ctx->skip;
  free(ctx);

  if (tok != L.reqTok || tab != L.tab) {
    itemlist_free(l);
    return;
  }
  L.paging = 0;
  if (!l) {
    L.more = 0;
    return;
  }

  if (skip == 0) {
    free(L.all);
    L.all = calloc((size_t)(l->n > 0 ? l->n : 1), sizeof *L.all);
    L.cap = l->n > 0 ? l->n : 1;
    L.n = 0;
    for (int i = 0; i < l->n; i++) {
      fill_lib_item(&L.all[L.n++], &l->items[i]);
    }
    L.tabs[L.tab].total = l->total >= 0 ? l->total : L.n;
    L.tabs[L.tab].loaded = 1;
    snprintf(L.cnt[L.tab], sizeof L.cnt[L.tab], "%d", L.tabs[L.tab].total);
    if (L.idx >= L.n) L.idx = L.n ? L.n - 1 : 0;
    timer_start(&L.gridIn, 0.3f + 0.12f);
    rail_paint(0);
    head_want();
    if (L.zone == 1 && !L.n) { L.zone = 0; L.ri = L.tab; }
    paint();
  } else {
    if (L.n + l->n > L.cap) {
      int ncap = (L.n + l->n) * 2;
      LibIt *na = realloc(L.all, (size_t)ncap * sizeof *L.all);
      if (na) { L.all = na; L.cap = ncap; }
    }
    for (int i = 0; i < l->n && L.n < L.cap; i++) {
      int dup = 0;
      for (int k = 0; k < L.n; k++) {
        if (!strcmp(L.all[k].it.id, l->items[i].id)) { dup = 1; break; }
      }
      if (!dup) fill_lib_item(&L.all[L.n++], &l->items[i]);
    }
  }
  L.more = more && l->n > 0;
  itemlist_free(l);
}

static void load_tab(int skip) {
  if (L.ntabs <= 0) return;
  LibTab *t = &L.tabs[L.tab];
  if (t->isFav) {
    L.reqTok++;
    load_favorites();
    rail_paint(0);
    head_want();
    paint();
    return;
  }

  if (skip == 0) {
    L.reqTok++;
    free(L.all);
    L.all = NULL;
    L.n = L.cap = 0;
    L.idx = 0;
    L.more = 0;
    L.shownId[0] = L.wantId[0] = 0;
    L.wantStage = 0;
    L.cur.on = L.prev.on = 0;
    tween_set(&L.gridY, 0);
  }
  L.paging = 1;

  CatalogDef d;
  memset(&d, 0, sizeof d);
  const char *type = !strcmp(t->ctype, "movies") ? "movie"
                   : !strcmp(t->ctype, "tvshows") ? "series"
                   : !strcmp(t->ctype, "boxsets") ? "boxsets"
                   : !strcmp(t->ctype, "homevideos") ? "homevideos"
                   : !strcmp(t->ctype, "musicvideos") ? "musicvideos"
                   : "all";
  snprintf(d.type, sizeof d.type, "%s", type);
  snprintf(d.url, sizeof d.url, "jf://items/%s?type=%s&sort=%s", t->id, type, S_KEY[sort_key()]);

  LibReqCtx *ctx = calloc(1, sizeof *ctx);
  ctx->tok = L.reqTok;
  ctx->tab = L.tab;
  ctx->skip = skip;
  sb_catalog_page(&d, skip, on_lib_page, ctx);
}

/* ---- the rail ----------------------------------------------------------------------------- */
static void rail_labels(void) {
  for (int i = 0; i < L.nb; i++) {
    if (i < L.ntabs) {
      snprintf(L.lbl[i], sizeof L.lbl[i], "%s", L.tabs[i].name);
      float cw = L.cnt[i][0] ? 12 + text_width(L.cnt[i], 26, 600, 0) : 0;
      L.lw[i] = text_width(L.lbl[i], 26, 600, 0) + cw + 26;
    } else {
      snprintf(L.lbl[i], sizeof L.lbl[i], "%s", T(S_LB[sort_key()]));
      L.lw[i] = text_width(L.lbl[i], 26, 600, 0) + 16 + 3 * 13 + 22 + 26;
    }
  }
}

static int is_open(int i) {
  int fi = L.zone == 0 ? L.ri : -1;
  return i == fi || i == L.tab || i == L.nb - 1;
}

static float btn_w(int i) {
  return is_open(i) ? 76 + L.lw[i] : 76;
}

static void rail_paint(int snap) {
  if (L.nb <= 0) return;
  rail_labels();
  float x = 0;
  int fi = L.zone == 0 ? L.ri : -1;
  float px[NB_MAX], pw[NB_MAX];
  for (int i = 0; i < L.nb; i++) {
    float w = btn_w(i);
    if (i == L.nb - 1) x = SB_W - 2 * RAIL_X - w;
    px[i] = x;
    pw[i] = w;
    if (snap || !L.laid) {
      tween_set(&L.bx[i], x);
      tween_set(&L.bw[i], w);
    } else {
      tween_to(&L.bx[i], x, GLIDE_DUR, GLIDE_EASE);
      tween_to(&L.bw[i], w, GLIDE_DUR, GLIDE_EASE);
    }
    tween_to(&L.la[i], is_open(i) ? 1 : 0, snap ? 0 : 0.18f, EASE_IN_OUT);
    if (snap || !L.laid) tween_set(&L.la[i], is_open(i) ? 1 : 0);
    x += w + 16;
  }
  L.laid = 1;
  if (fi != L.tab) pill_to(&L.pc, px[L.tab], RAIL_Y, pw[L.tab], 76);
  else pill_hide(&L.pc);
  if (fi != L.nb - 1) pill_to(&L.ps, px[L.nb - 1], RAIL_Y, pw[L.nb - 1], 76);
  else pill_hide(&L.ps);
  if (fi >= 0) pill_to(&L.pf, px[fi], RAIL_Y, pw[fi], 76);
  else pill_hide(&L.pf);
}

/* ---- the head ----------------------------------------------------------------------------- */
static void head_facts(const Item *h, const cJSON *m, Facts *F) {
  const LibIt *o = NULL;
  for (int j = 0; j < L.n; j++) if (!strcmp(L.all[j].it.id, h->id)) { o = &L.all[j]; break; }
  memset(F, 0, sizeof *F);
  if (m) {
    const char *rel = js_str(m, "releaseInfo", js_str(m, "year", ""));
    const char *rt = js_str(m, "runtime", "");
    const char *ir = js_str(m, "imdbRating", "");
    char irb[16];
    {
      const cJSON *n = cJSON_GetObjectItemCaseSensitive(m, "imdbRating");
      if (cJSON_IsNumber(n) && n->valuedouble > 0) {
        snprintf(irb, sizeof irb, "%.1f", n->valuedouble);
        ir = irb;
      }
    }
    snprintf(F->meta, sizeof F->meta, "%s %s %s%s", rel, rt, *ir ? "IMDb " : "", ir);
    const cJSON *gs = js_arr(m, "genres");
    if (gs) {
      int n = 0;
      const cJSON *g;
      cJSON_ArrayForEach(g, gs) {
        if (n >= 3 || !cJSON_IsString(g)) break;
        size_t l = strlen(F->gen);
        snprintf(F->gen + l, sizeof F->gen - l, "%s%s", n ? T(", ") : "", T(g->valuestring));
        n++;
      }
    }
    snprintf(F->desc, sizeof F->desc, "%s", js_str(m, "description", ""));
  } else if (o) {
    snprintf(F->meta, sizeof F->meta, "%s", o->it.metaLine);
    snprintf(F->desc, sizeof F->desc, "%s", o->it.description);
  }
  if (o && o->cw) {
    if (o->left < 1) snprintf(F->lft, sizeof F->lft, "%s", T("Less than a minute left"));
    else {
      char r[32];
      int mn = (int)(o->left + 0.5f);
      sb_fmt_runtime(mn < 1 ? 1 : mn, r, sizeof r);
      snprintf(F->lft, sizeof F->lft, "%s", T1("{t} left", "t", r));
    }
    F->left = 1;
    F->pct = o->pct;
  } else if (o && o->done) {
    snprintf(F->lft, sizeof F->lft, "%s", T("Watched"));
  }
}

static void on_head_meta(cJSON *m, void *ud) {
  (void)ud;
  if (!m || SCR != SCR_LIB || !L.cur.on || strcmp(js_str(m, "id", ""), L.cur.it.id)) return;
  Facts F;
  head_facts(&L.cur.it, m, &F);
  if (!memcmp(&F, &L.cur.f, FACTS_WORDS)) return;
  L.fprev = L.cur.f;
  L.cur.f = F;
  timer_start(&L.factsIn, 0.35f);
}

static void meta_once(const Item *it) {
  static char asked[16][SB_ID];
  static double askedAt[16];
  static int an;
  double now = app_now();
  if (sb_meta_cached(it->type, it->id)) return;
  for (int i = 0; i < 16; i++) if (!strcmp(asked[i], it->id) && now - askedAt[i] < 15) return;
  snprintf(asked[an], sizeof asked[an], "%s", it->id);
  askedAt[an] = now;
  an = (an + 1) % 16;
  sb_meta(it->type, it->id, on_head_meta, NULL);
}

static void head_ahead(int idx) {
  for (int d = -2; d <= 2; d++) {
    const LibIt *o = at(idx + d);
    if (!o) continue;
    char bu[512];
    if (d) {
      const char *b = sb_bg_mid(&o->it, bu, sizeof bu);
      if (b && *b) img_prefetch(b, 1280, 720);
    }
    if (o->it.logo[0]) img_prefetch_pri(o->it.logo, 520, 140);
    meta_once(&o->it);
  }
}

static void logos_ahead(int idx) {
  for (int d = -COLS - 1; d <= COLS + 1; d++) {
    const LibIt *o = at(idx + d);
    if (!o) continue;
    if (o->it.logo[0]) img_prefetch_pri(o->it.logo, 520, 140);
  }
}

static void head_want(void) {
  logos_ahead(L.zone == 1 ? L.idx : 0);
  const LibIt *o = at(L.zone == 1 ? L.idx : 0);
  if (!o) {
    if (L.cur.on) {
      L.prev = L.cur;
      L.cur.on = 0;
      timer_start(&L.headIn, 0.35f);
    }
    L.shownId[0] = L.wantId[0] = 0;
    L.wantStage = 0;
    return;
  }
  if (!strcmp(L.shownId, o->it.id)) {
    L.wantStage = 0;
    L.wantId[0] = 0;
    return;
  }
  if (L.wantStage && !strcmp(L.wantId, o->it.id)) return;
  snprintf(L.wantId, sizeof L.wantId, "%s", o->it.id);
  L.wantIdx = L.zone == 1 ? L.idx : 0;
  L.wantStage = 1;
  L.wantAt = app_now() + (L.shownId[0] ? 0.22 : 0);
}

static void head_tick(void) {
  double now = app_now();
  {
    static double lgAt;
    if (now - lgAt > 0.5) { lgAt = now; logos_ahead(L.zone == 1 ? L.idx : 0); }
  }
  if (L.wantStage == 1 && now >= L.wantAt) {
    const LibIt *o = at(L.wantIdx);
    if (!o) { L.wantStage = 0; return; }
    snprintf(L.shownId, sizeof L.shownId, "%s", o->it.id);
    L.wantStage = 2;
    snprintf(L.hLogo, sizeof L.hLogo, "%s", o->it.logo);
    if (L.hLogo[0]) img_prefetch_pri(L.hLogo, 520, 140);
    L.logoDeadline = now + 0.7;
    L.metaDeadline = now + 0.45;
    meta_once(&o->it);
    head_ahead(L.zone == 1 ? L.idx : 0);
    char bu[512], pu[512];
    bg_set(sb_bg_mid(&o->it, bu, sizeof bu), 0, sb_poster_of(&o->it, pu, sizeof pu));
  }
  if (L.wantStage == 2) {
    const LibIt *o = at(L.wantIdx);
    if (!o) { L.wantStage = 0; return; }
    cJSON *m = sb_meta_cached(o->it.type, o->it.id);
    int ready = (!L.hLogo[0] || img_loaded(L.hLogo) || img_failed(L.hLogo) || now >= L.logoDeadline) &&
                (m || now >= L.metaDeadline);
    if (L.hLogo[0]) img_get(L.hLogo, 520, 140, NULL);
    if (ready) {
      L.wantStage = 0;
      L.wantId[0] = 0;
      if (L.hLogo[0] && !img_loaded(L.hLogo)) L.hLogo[0] = 0;
      float k = L.headIn.on ? timer_x(&L.headIn) : 1;
      if (L.cur.on && k > 0.5f) L.prev = L.cur;
      L.cur.it = o->it;
      L.cur.on = 1;
      snprintf(L.cur.logo, sizeof L.cur.logo, "%s", L.hLogo);
      head_facts(&o->it, m, &L.cur.f);
      L.factsIn.on = 0;
      timer_start(&L.headIn, 0.35f);
    }
  }
}

/* ---- the screen --------------------------------------------------------------------------- */
static void lift(int i) {
  if (i == L.fcur) return;
  L.fold = L.fcur;
  tween_set(&L.osc, L.fsc.v);
  tween_to(&L.osc, 1, 0.24f, EASE_OUT);
  L.fcur = i;
  tween_set(&L.fsc, 1);
  if (i >= 0) {
    tween_to(&L.fsc, 1.05f, 0.24f, EASE_OUT);
    static double last;
    if (focus_pops(&last)) timer_start(&L.ringPop, 0.2f);
    else L.ringPop.on = 0;
  }
}

static void paint(void) {
  rail_paint(0);
  head_want();
  lift(L.zone == 1 ? L.idx : -1);
  tween_to(&L.ringA, L.zone == 1 ? 1 : 0, 0.16f, EASE_IN_OUT);
  int row = L.zone == 1 ? L.idx / COLS : 0;
  tween_to(&L.gridY, -row * LROWH, 0.32f, EASE_OUT);
}

static void refresh_state(int forceReload) {
  unsigned sig = sb_addons_sig();
  const char *uid = sb_user_id();
  int userChanged = strcmp(L.uid, uid) != 0;
  int viewsChanged = L.viewsSig != sig;
  if (!L.built || userChanged || viewsChanged || forceReload) {
    L.built = 1;
    L.ver = lib_version();
    L.viewsSig = sig;
    snprintf(L.uid, sizeof L.uid, "%s", uid);
    load_tabs();
    if (userChanged) { L.tab = 0; L.ri = 0; L.zone = 0; }
    load_tab(0);
  } else if (L.ver != lib_version()) {
    L.ver = lib_version();
    if (L.tabs[L.tab].isFav) load_tab(0);
    else {
      for (int i = 0; i < L.n; i++) {
        CwInfo ci;
        L.all[i].cw = lib_cw_info(&L.all[i].it, &ci);
        if (L.all[i].cw) { L.all[i].pct = ci.pct; L.all[i].left = ci.leftMin; }
        L.all[i].done = lib_item_watched(&L.all[i].it);
      }
    }
  }
}

static void enter(const void *p) {
  (void)p;
  if (!L.built) L.zone = 0;
  refresh_state(0);
  L.pc.dur = L.ps.dur = L.pf.dur = GLIDE_DUR;
  L.cur.on = L.cur.on && L.shownId[0];
  L.prev.on = 0;
  L.headIn.on = L.factsIn.on = 0;
  rail_paint(1);
  if (L.zone == 1 && !L.n) { L.zone = 0; L.ri = L.tab; }
  if (L.cur.on) {
    char bu[512], pu[512];
    bg_set(sb_bg_mid(&L.cur.it, bu, sizeof bu), 0, sb_poster_of(&L.cur.it, pu, sizeof pu));
  }
  L.fcur = L.fold = -1;
  paint();
  tween_set(&L.gridY, L.gridY.to);
  timer_start(&L.gridIn, 0.3f + 0.12f);
  if (L.cur.on) timer_start(&L.headIn, 0.35f);
}

int lib_warm(void) {
  if (SCR == SCR_LIB) return 1;
  if (!L.built) {
    L.zone = 0;
    refresh_state(1);
    return 0;
  }
  return 1;
}

void lib_from_bar(void) {
  L.zone = 0;
  L.ri = L.tab;
  paint();
}

static const Item *focused(void) {
  const LibIt *o = L.zone == 1 ? at(L.idx) : NULL;
  return o ? &o->it : NULL;
}

static int key(int k) {
  if (L.zone == 0) {
    int r0 = L.ri;
    if (k == K_RIGHT) { if (L.ri < L.nb - 1) L.ri++; else nudge_start(&L.nudge, k); }
    else if (k == K_LEFT) { if (L.ri > 0) L.ri--; else nudge_start(&L.nudge, k); }
    if (L.ri != r0) sound_play(SND_FILTER);
    if ((k == K_RIGHT || k == K_LEFT) && L.ri < L.ntabs && L.ri != L.tab) {
      L.tab = L.ri;
      L.idx = 0;
      load_tab(0);
    } else if (k == K_UP) {
      topnav_focus();
      rail_paint(0);
      return 1;
    } else if (k == K_OK && L.ri == L.nb - 1) {
      int si = (sort_key() + 1) % 4;
      store_set("libSort", S_KEY[si]);
      sound_play(SND_FILTER);
      L.idx = 0;
      timer_start(&L.press, 0.25f);
      load_tab(0);
      return 1;
    } else if (k == K_DOWN || (k == K_OK && L.ri < L.ntabs)) {
      L.ri = L.tab;
      if (L.n) L.zone = 1;
      else nudge_start(&L.nudge, k);
    } else if (k == K_BACK) {
      return 0;
    }
    paint();
    return 1;
  }

  if (k == K_RIGHT) { if (L.idx % COLS < COLS - 1 && L.idx < L.n - 1) L.idx++; else nudge_start(&L.nudge, k); }
  else if (k == K_LEFT) { if (L.idx % COLS > 0) L.idx--; else nudge_start(&L.nudge, k); }
  else if (k == K_DOWN) {
    if (L.idx + COLS < L.n) L.idx += COLS;
    else if (L.idx / COLS < (L.n - 1) / COLS) L.idx = L.n - 1;
    else nudge_start(&L.nudge, k);
  } else if (k == K_UP) {
    if (L.idx >= COLS) L.idx -= COLS;
    else { L.zone = 0; L.ri = L.tab; }
  } else if (k == K_BACK) {
    return 0;
  }
  paint();
  return 1;
}

static void tick(float dt) {
  if (L.built) refresh_state(0);
  if (!L.tabs[L.tab].isFav && L.more && !L.paging && L.n > 0) {
    int rows = (L.n + COLS - 1) / COLS;
    if ((L.idx / COLS) >= rows - 3) load_tab(L.n);
  }
  for (int i = 0; i < L.nb; i++) {
    tween_tick(&L.bx[i], dt);
    tween_tick(&L.la[i], dt);
    tween_tick(&L.bw[i], dt);
  }
  pill_tick(&L.pc, dt);
  pill_tick(&L.ps, dt);
  pill_tick(&L.pf, dt);
  timer_tick(&L.press, dt);
  nudge_tick(&L.nudge, dt);
  tween_tick(&L.gridY, dt);
  tween_tick(&L.sortDot, dt);
  tween_tick(&L.fsc, dt);
  tween_tick(&L.osc, dt);
  tween_tick(&L.ringA, dt);
  timer_tick(&L.ringPop, dt);
  timer_tick(&L.gridIn, dt);
  timer_tick(&L.headIn, dt);
  timer_tick(&L.factsIn, dt);
  head_tick();
}

static float col_x(int c) {
  float x = GRID_X + c * LSTEP;
  return app_rtl() ? SB_W - x - LW : x;
}

static void rail_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topNav.active = 0;
  if (was || L.zone != 0 || L.ri != i) {
    L.zone = 0;
    L.ri = i;
    if (i < L.ntabs && i != L.tab) {
      L.tab = i;
      L.idx = 0;
      load_tab(0);
    } else {
      paint();
    }
  }
}

static void card_focus(int i, int b) {
  (void)b;
  int was = topNav.active;
  topNav.active = 0;
  if (was || L.zone != 1 || L.idx != i) {
    L.zone = 1;
    L.idx = i;
    paint();
  }
}

static void draw_card(const LibIt *o, float x, float y, int load) {
  const char *src = o->poster;
  GLuint t = src[0] && (load || img_shaped_loaded(src, (int)LW, (int)LH, CARD_R, 0))
           ? img_get_shaped(src, (int)LW, (int)LH, CARD_R, 0) : 0;
  int failed = !t && (!src[0] || img_shaped_failed(src, (int)LW, (int)LH, CARD_R, 0));
  if (!failed) ph_picture(t, x, y, LW, LH, CARD_R, WHITE_A(255));
  else card_standin(&o->it, x, y, LW, LH, CARD_R, 0, 0);
  if (o->done) {
    float bx = app_rtl() ? x + 12 : x + LW - 12 - 46;
    gfx_shadow(bx, y + 14, 46, 46, 23, 10, BLACK_A(140));
    gfx_circle(bx + 23, y + 12 + 23, 23, acc_a(0.96f));
    icon_draw("check", bx + 9, y + 12 + 9, 28, WHITE_A(255));
  }
  if (o->cw) {
    gfx_rrect(x + 12, y + LH - 12 - 5, LW - 24, 5, 2.5f, WHITE_A(64));
    float pw = (LW - 24) * clampf(o->pct, 0, 1);
    if (pw > 1) gfx_rrect(app_rtl() ? x + LW - 12 - pw : x + 12, y + LH - 12 - 5, pw, 5, 2.5f, WHITE_A(255));
  }
}

static void facts_draw(Facts *F, float hx, float y, int al, int rtl) {
  float mw;
  if (!F->measured || ((F->meta[0] || F->gen[0]) && meta_stale(&F->mp))) {
    F->measured = 1;
    if (F->meta[0] || F->gen[0]) meta_prep(&F->mp, F->meta, F->gen, NULL, 25);
    F->lftW = F->lft[0] ? text_width(F->lft, 25, 600, 0) : 0;
  }
  if (F->meta[0] || F->gen[0]) mw = meta_draw_p(&F->mp, hx, y, WHITE_A(255), al);
  else mw = text_draw(F->bits, hx, y, 25, 600, WHITE_A(255), 0, 0, al);
  if (F->lft[0]) {
    float lx = mw > 0 ? 22 : 0, tw = F->lftW;
    text_draw(F->lft, rtl ? hx - mw - lx : hx + mw + lx, y, 25, 600, WHITE_A(255), 0, 0, al);
    if (F->left) {
      float bx = rtl ? hx - mw - lx - tw - 18 - 200 : hx + mw + lx + tw + 18;
      float by = y + text_line_height(25) / 2 - 3;
      gfx_rrect(bx, by, 200, 6, 3, WHITE_A(64));
      float pw = 200 * clampf(F->pct, 0, 1);
      gfx_rrect(rtl ? bx + 200 - pw : bx, by, pw, 6, 3, WHITE_A(255));
    }
  }
  y += text_line_height(25) + 12;
  if (F->desc[0]) text_draw_wrapped(F->desc, hx, y, 1150, 2, 27, 400, WHITE_A(209), 0, al, 40);
}

static void head_draw(Head *h, Facts *old, float a, float fk) {
  if (a <= 0.001f) return;
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float hx = rtl ? SB_W - 48 : 48;
  gfx_opacity_push(a);
  float y = 104, asp;
  GLuint lt = h->logo[0] ? img_get(h->logo, 520, 140, &asp) : 0;
  if (lt) {
    float w = 520, hh = w / asp;
    if (hh > 140) { hh = 140; w = hh * asp; }
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", h->it.id);
    sx_image(sk, lt, rtl ? hx - w : hx, y, w, hh, 0, WHITE_A(255), 0, 0, 1, 1);
    y += hh;
  } else {
    char sk[80];
    snprintf(sk, sizeof sk, "logo:%s", h->it.id);
    sx_text_wrapped(sk, h->it.name, hx, y, 1200, 1, 64, 800, WHITE_A(255), -1, al, 64 * 1.05f);
    y += 64 * 1.05f;
  }
  y += 18;
  if (old && fk < 1) {
    gfx_opacity_push(1 - fk);
    facts_draw(old, hx, y, al, rtl);
    gfx_opacity_pop();
    gfx_opacity_push(fk);
    facts_draw(&h->f, hx, y, al, rtl);
    gfx_opacity_pop();
  } else {
    facts_draw(&h->f, hx, y, al, rtl);
  }
  gfx_opacity_pop();
}

static void draw(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float hx = rtl ? SB_W - 48 : 48;
  float melt = btr_melt();
  if (melt > 0) gfx_opacity_push(1 - melt);
  gfx_rrect_v(0, 0, SB_W, 380, 0, RGBA(12, 11, 17, 0), RGBA(12, 11, 17, 89));
  gfx_rrect_v(0, 380, SB_W, 220, 0, RGBA(12, 11, 17, 89), RGBA(12, 11, 17, 235));
  gfx_rect(0, 600, SB_W, SB_H - 600, RGBA(12, 11, 17, 235));
  if (melt > 0) { gfx_opacity_pop(); gfx_opacity_push(1 - 0.4f * melt); }

  {
    float k = L.headIn.on ? ease_apply(EASE_CSS_EASE, timer_x(&L.headIn)) : 1;
    if (L.prev.on && k < 1) head_draw(&L.prev, NULL, 1 - k, 0);
    if (L.cur.on) head_draw(&L.cur, L.factsIn.on ? &L.fprev : NULL, k, L.factsIn.on ? ease_apply(EASE_CSS_EASE, timer_x(&L.factsIn)) : 1);
  }
  if (melt > 0) { gfx_opacity_pop(); gfx_opacity_push(1 - 0.81f * melt); }

  float nx = L.zone == 0 ? nudge_x(&L.nudge) : 0, ny = L.zone == 0 ? nudge_y(&L.nudge) : 0;
  #define RX(px, w) (rtl ? SB_W - RAIL_X - (px) - (w) : RAIL_X + (px))
  {
    const Pill *ps[2] = { &L.pc, &L.ps };
    for (int k = 0; k < 2; k++) {
      const Pill *p = ps[k];
      if (p->a.v > 0.001f) {
        gfx_opacity_push(p->a.v);
        gfx_rrect(RX(p->x.v, p->w.v), RAIL_Y, p->w.v, 76, 38, WHITE_A(41));
        gfx_opacity_pop();
      }
    }
  }
  if (L.pf.a.v > 0.001f) {
    float pk = L.press.on ? (timer_x(&L.press) < 0.36f ? 1 - 0.04f * timer_x(&L.press) / 0.36f : 0.96f + 0.04f * (timer_x(&L.press) - 0.36f) / 0.64f) : 1;
    float px = RX(L.pf.x.v, L.pf.w.v) + nx;
    gfx_opacity_push(L.pf.a.v);
    gfx_scale_push(pk, pk, px, RAIL_Y + 38);
    gfx_rrect(px, RAIL_Y + ny, L.pf.w.v, 76, 38, WHITE_A(255));
    gfx_scale_pop();
    gfx_opacity_pop();
  }
  for (int i = 0; i < L.nb; i++) {
    int f = L.zone == 0 && i == L.ri, open = is_open(i);
    float w = L.bw[i].v > 1 ? L.bw[i].v : btn_w(i), x = RX(L.bx[i].v, w), bxn = f ? nx : 0, byn = f ? ny : 0;
    hit_add(x, RAIL_Y, w, 76, rail_focus, NULL, i, 0);
    if (!open && L.la[i].v < 0.999f) gfx_circle(rtl ? x + w - 38 : x + 38, RAIL_Y + 38, 38, WHITE_A((int)(41 * (1 - L.la[i].v))));
    uint32_t fg = f ? RGB(0x15, 0x13, 0x1c) : WHITE_A(255);
    const char *ic = i < L.ntabs ? L.tabs[i].icon : "lib_sort";
    icon_draw(ic, (rtl ? x + w - 21 - 34 : x + 21) + bxn, RAIL_Y + 21 + byn, 34, fg);
    float ok = L.lw[i] > 1 ? (w - 76) / L.lw[i] : 0;
    ok = ok < 0 ? 0 : ok > 1 ? 1 : ok;
    float la = L.la[i].v < ok * ok ? L.la[i].v : ok * ok;
    if (la > 0.001f) {
      gfx_opacity_push(la);
      gfx_clip_push(x, RAIL_Y, w - 18, 76);
      float tx = (rtl ? x + w - 66 : x + 66) + bxn;
      float ty = RAIL_Y + 38 - text_line_height(26) / 2.0f + byn;
      float tw = text_draw(L.lbl[i], tx, ty, 26, 600, fg, 0, 0, al);
      if (i < L.ntabs) {
        if (L.cnt[i][0]) text_draw(L.cnt[i], rtl ? tx - tw - 12 : tx + tw + 12, ty, 26, 600, col_alpha(fg, 0.6f), 0, 0, al);
      } else {
        float d0 = rtl ? tx - tw - 16 - 5 : tx + tw + 16 + 5, cy = RAIL_Y + 38 + byn, dir = rtl ? -1 : 1;
        tween_to(&L.sortDot, (float)sort_key(), GLIDE_DUR, GLIDE_EASE);
        float xx = d0 - 3.5f * dir;
        for (int d = 0; d < 4; d++) {
          float k = 1 - fabsf(d - L.sortDot.v);
          k = k < 0 ? 0 : k;
          float dw = 7 + 15 * k;
          gfx_rrect(rtl ? xx - dw : xx, cy - 3.5f, dw, 7, 3.5f, col_mix(col_alpha(fg, 0.32f), fg, k));
          xx += dir * (dw + 6);
        }
      }
      gfx_clip_pop();
      gfx_opacity_pop();
    }
  }
  #undef RX

  if (melt > 0) gfx_opacity_pop();
  gfx_clip_push(34, GRID_TOP, SB_W - 34, SB_H - GRID_TOP);
  if (!L.n) {
    float y = GRID_TOP + 14 + 30;
    if (L.paging) {
      text_draw(T("Loading…"), hx, y, 30, 600, WHITE_A(217), 0, SB_W - 96, al);
    } else if (L.ntabs > 0 && L.tabs[L.tab].isFav) {
      text_draw(T("No favorites yet"), hx, y, 30, 600, WHITE_A(217), 0, SB_W - 96, al);
      text_draw(T("Hold OK on any title (or use + Library) to favorite it."), hx, y + text_line_height(30) + 10, 25, 400, WHITE_A(191), 0, SB_W - 96, al);
    } else {
      text_draw(T("Nothing in this library yet."), hx, y, 30, 600, WHITE_A(217), 0, SB_W - 96, al);
      text_draw(T("Try another library or sort order."), hx, y + text_line_height(30) + 10, 25, 400, WHITE_A(191), 0, SB_W - 96, al);
    }
  }

  float gy = L.gridY.v;
  int r0 = (int)(-gy / LROWH + 0.5f), fr = L.idx / COLS, rows = (L.n + COLS - 1) / COLS;
  float gx = L.zone == 1 ? nudge_x(&L.nudge) : 0, gyn = L.zone == 1 ? nudge_y(&L.nudge) : 0;
  for (int pass = 0; pass < 2; pass++) {
    for (int r = r0 - 1; r <= r0 + 2; r++) {
      if (r < 0 || r >= rows) continue;
      float y = ROW0_Y + r * LROWH + gy;
      if (y > SB_H || y + LH < GRID_TOP) continue;
      int near = r >= fr - 1 && r <= fr + 3;
      for (int c = 0; c < COLS; c++) {
        int i = r * COLS + c;
        if (i >= L.n) break;
        const LibIt *o = at(i);
        float x = col_x(c);
        int isF = L.zone == 1 && i == L.idx;
        if (isF != pass) continue;
        hit_add(x, y, LW, LH, card_focus, NULL, i, 0);
        float ia = 1, iy = 0;
        if (L.gridIn.on) {
          float t = L.gridIn.t - (c < 4 ? c * 0.03f : 0.12f);
          float k = clampf(t / 0.3f, 0, 1);
          k = 1 - powf(1 - k, 5);
          ia = k;
          iy = 26 * (1 - k);
        }
        ia *= 1 - (isF ? 0.15f : 0.81f) * melt;
        if (ia < 1) gfx_opacity_push(ia);
        float hold = isF ? app_hold_progress() : 0;
        unsigned long long lk = lift_key(&L, i);
        gfx_offset_push(isF ? gx + app_card_shake_dx() : 0, (isF ? gyn : 0) + iy);
        lift_begin(lk, isF, hold, x, y, LW, LH, CARD_R);
        draw_card(o, x, y, isF || near);
        if (hold > 0) hold_trace_draw(x, y, LW, LH, CARD_R, ease_apply(EASE_IN_OUT, hold));
        {
          static int mk = -1;
          if (isF && btr_playing() && melt > 0.9f) mk = i;
          if (melt > 0.01f && i == mk) board_playing_mark(x, y, LH, melt);
        }
        lift_end(lk, x, y, LW, LH, CARD_R);
        gfx_offset_pop();
        if (ia < 1) gfx_opacity_pop();
      }
    }
  }
  gfx_clip_pop();
}

static int origin(float *x, float *y) {
  if (L.zone != 1 || !L.n || topNav.active) return 0;
  int c = L.idx % COLS, r = L.idx / COLS;
  *x = col_x(c) + LW / 2;
  *y = ROW0_Y + r * LROWH + L.gridY.v + LH / 2;
  return 1;
}

static void lib_open(const Item *it) {
  app_open_item(it);
}

Screen libScreen = { enter, NULL, key, tick, draw, focused, lib_open, NULL, origin };
