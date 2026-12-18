/* Watch Paths engine: loads curated franchise watch-order packs (attributed to MakD/AFinity, GPL-3.0,
   and tjklint/jellyfin-doomsday), matches them against the user's Jellyfin library via TMDB/IMDb/TVDB IDs,
   tracks movie & per-season TV progress, and feeds both the Home row and Watch Path screen. */
#include "core/watchpath.h"
#include "core/jellyfin.h"
#include "core/json.h"
#include "core/net.h"
#include "core/store.h"
#include "core/app.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_PACKS 32
#define MAX_JF_ITEMS 8192
#define MAX_SERIES_CACHE 256
#define MAX_SEASONS_PER_SERIES 64

typedef struct {
  char jfId[SB_ID];
  int isTv;
  int tmdb;
  char imdb[20];
  int tvdb;
  int played;
  double posTicks;
  float pct;
  int hasBackdrop;
} JfIndexItem;

typedef struct {
  int index;
  int episodes;
  int unplayed;
  int played;
  int missing;
} JfSeasonInfo;

typedef struct {
  char seriesId[SB_ID];
  JfSeasonInfo seasons[MAX_SEASONS_PER_SERIES];
  int nSeasons;
  int fetched;
  int fetching;
} SeriesSeasons;

static WpPack g_packs[MAX_PACKS];
static int g_npacks = 0;
static unsigned g_wp_ver = 1;
static int g_loaded = 0;
static int g_fetching = 0;
static unsigned g_fetch_gen = 1;
static char g_user_sig[384] = "";
static SeriesSeasons g_series_cache[MAX_SERIES_CACHE];
static int g_nseries_cache = 0;

static void wp_copy(char *dst, size_t cap, const char *src) {
  if (!cap) return;
  if (!src) { dst[0] = 0; return; }
  snprintf(dst, cap, "%.*s", (int)(cap - 1), src);
}

static uint32_t parse_hex_color(const char *s, uint32_t def) {
  if (!s || !*s) return def;
  if (*s == '#') s++;
  if (strlen(s) != 6) return def;
  char *end = NULL;
  unsigned long rgb = strtoul(s, &end, 16);
  if (!end || *end) return def;
  return 0xff000000u | (uint32_t)(rgb & 0x00ffffffu);
}

static void user_sig(char *out, size_t cap) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  snprintf(out, cap, "%s|%s", srv ? srv : "", uid ? uid : "");
}

static void build_img_url(const char *srv, const char *itemId, const char *kind,
                          const char *params, const char *tok, char *out, size_t cap) {
  if (!srv || !*srv || !itemId || !*itemId) {
    if (cap) out[0] = 0;
    return;
  }
  if (tok && *tok) {
    if (params && *params)
      snprintf(out, cap, "%s/Items/%s/Images/%s?%s&api_key=%s", srv, itemId, kind, params, tok);
    else
      snprintf(out, cap, "%s/Items/%s/Images/%s?api_key=%s", srv, itemId, kind, tok);
  } else {
    if (params && *params)
      snprintf(out, cap, "%s/Items/%s/Images/%s?%s", srv, itemId, kind, params);
    else
      snprintf(out, cap, "%s/Items/%s/Images/%s", srv, itemId, kind);
  }
}

static int find_node_by_key(const WpPack *p, const char *key) {
  if (!p || !key) return -1;
  for (int i = 0; i < p->nNodes; i++) {
    if (!strcmp(p->nodes[i].key, key)) return i;
  }
  return -1;
}

static void parse_pack_file(const char *path) {
  if (g_npacks >= MAX_PACKS) return;
  FILE *f = fopen(path, "rb");
  if (!f) return;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return; }
  long sz = ftell(f);
  if (sz <= 0 || sz > 2 * 1024 * 1024) { fclose(f); return; }
  rewind(f);
  char *buf = malloc((size_t)sz + 1);
  if (!buf) { fclose(f); return; }
  size_t rd = fread(buf, 1, (size_t)sz, f);
  fclose(f);
  buf[rd] = 0;

  cJSON *j = cJSON_Parse(buf);
  free(buf);
  if (!j || !cJSON_IsObject(j)) { cJSON_Delete(j); return; }

  const char *id = js_str(j, "id", "");
  const char *name = js_str(j, "name", "");
  const cJSON *nodesArr = js_arr(j, "nodes");
  const cJSON *routesObj = js_obj(j, "routes");
  if (!*id || !*name || !nodesArr || !routesObj) { cJSON_Delete(j); return; }

  int nNodes = cJSON_GetArraySize(nodesArr);
  if (nNodes <= 0) { cJSON_Delete(j); return; }

  WpPack p;
  memset(&p, 0, sizeof p);
  wp_copy(p.id, sizeof p.id, id);
  wp_copy(p.name, sizeof p.name, name);
  wp_copy(p.shortName, sizeof p.shortName, js_str(j, "shortName", name));
  wp_copy(p.category, sizeof p.category, js_str(j, "category", "other"));
  p.popularity = (int)js_num(j, "popularity", 0);
  const cJSON *theme = js_obj(j, "theme");
  p.accent = parse_hex_color(theme ? js_str(theme, "accent", "#7b5bf5") : "#7b5bf5", 0xff7b5bf5u);
  p.nextStopIdx = -1;

  p.nodes = calloc((size_t)nNodes, sizeof(WpNode));
  p.matches = calloc((size_t)nNodes, sizeof(WpMatch));
  if (!p.nodes || !p.matches) {
    free(p.nodes); free(p.matches); cJSON_Delete(j); return;
  }

  const cJSON *nj = NULL;
  cJSON_ArrayForEach(nj, nodesArr) {
    if (!cJSON_IsObject(nj)) continue;
    const char *key = js_str(nj, "key", "");
    const char *title = js_str(nj, "title", "");
    if (!*key || !*title) continue;
    WpNode *nd = &p.nodes[p.nNodes++];
    wp_copy(nd->key, sizeof nd->key, key);
    wp_copy(nd->title, sizeof nd->title, title);
    wp_copy(nd->group, sizeof nd->group, js_str(nj, "group", ""));
    wp_copy(nd->imdb, sizeof nd->imdb, js_str(nj, "imdb", ""));
    nd->tmdb = (int)js_num(nj, "tmdb", 0);
    nd->tvdb = (int)js_num(nj, "tvdb", 0);
    nd->isTv = !strcasecmp(js_str(nj, "type", "movie"), "tv");
    nd->year = (int)js_num(nj, "year", 0);
    const cJSON *sarr = js_arr(nj, "seasons");
    const cJSON *sj = NULL;
    cJSON_ArrayForEach(sj, sarr) {
      if (cJSON_IsNumber(sj) && nd->nSeasons < 16) {
        nd->seasons[nd->nSeasons++] = sj->valueint;
      }
    }
  }

  int nRoutes = 0;
  for (const cJSON *rj = routesObj->child; rj; rj = rj->next) nRoutes++;
  if (p.nNodes <= 0 || nRoutes <= 0) {
    free(p.nodes); free(p.matches); cJSON_Delete(j); return;
  }

  p.routes = calloc((size_t)nRoutes, sizeof(WpRoute));
  if (!p.routes) {
    free(p.nodes); free(p.matches); cJSON_Delete(j); return;
  }

  int releaseIdx = -1;
  for (const cJSON *rj = routesObj->child; rj; rj = rj->next) {
    if (!cJSON_IsObject(rj) || !rj->string) continue;
    WpRoute *rt = &p.routes[p.nRoutes];
    wp_copy(rt->id, sizeof rt->id, rj->string);
    wp_copy(rt->name, sizeof rt->name, js_str(rj, "name", rj->string));
    wp_copy(rt->description, sizeof rt->description, js_str(rj, "description", ""));
    const cJSON *karr = js_arr(rj, "keys");
    const cJSON *kj = NULL;
    cJSON_ArrayForEach(kj, karr) {
      if (!cJSON_IsString(kj) || !kj->valuestring || rt->nKeys >= 256) continue;
      int idx = find_node_by_key(&p, kj->valuestring);
      if (idx >= 0) rt->nodeIdx[rt->nKeys++] = idx;
    }
    if (rt->nKeys > 0) {
      if (!strcmp(rt->id, "release")) releaseIdx = p.nRoutes;
      p.nRoutes++;
    }
  }

  cJSON_Delete(j);
  if (p.nRoutes <= 0) {
    free(p.nodes); free(p.matches); free(p.routes); return;
  }
  p.defaultRoute = releaseIdx >= 0 ? releaseIdx : 0;
  g_packs[g_npacks++] = p;
}

static int pack_cmp_pop(const void *a, const void *b) {
  const WpPack *pa = a, *pb = b;
  if (pb->popularity != pa->popularity) return pb->popularity - pa->popularity;
  return strcasecmp(pa->name, pb->name);
}

void wp_init(const char *assetDir) {
  for (int i = 0; i < g_npacks; i++) {
    free(g_packs[i].nodes);
    free(g_packs[i].matches);
    free(g_packs[i].routes);
  }
  memset(g_packs, 0, sizeof g_packs);
  g_npacks = 0;
  g_loaded = 0;
  g_fetching = 0;
  g_nseries_cache = 0;
  g_user_sig[0] = 0;

  if (!assetDir || !*assetDir) return;
  char dir[1024];
  snprintf(dir, sizeof dir, "%s/watch_paths", assetDir);
  DIR *d = opendir(dir);
  if (!d) {
    fprintf(stderr, "[wp] no watch_paths folder at %s\n", dir);
    return;
  }
  struct dirent *e;
  while ((e = readdir(d)) != NULL) {
    size_t len = strlen(e->d_name);
    if (len < 6 || strcasecmp(e->d_name + len - 5, ".json")) continue;
    if (!strcasecmp(e->d_name, "schema.json")) continue;
    char full[1280];
    snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
    parse_pack_file(full);
  }
  closedir(d);

  if (g_npacks > 1) qsort(g_packs, (size_t)g_npacks, sizeof g_packs[0], pack_cmp_pop);
  fprintf(stderr, "[wp] loaded %d Watch Paths packs\n", g_npacks);
}

static SeriesSeasons *find_series_cache(const char *seriesId) {
  if (!seriesId || !*seriesId) return NULL;
  for (int i = 0; i < g_nseries_cache; i++) {
    if (!strcmp(g_series_cache[i].seriesId, seriesId)) return &g_series_cache[i];
  }
  return NULL;
}

static SeriesSeasons *get_or_add_series_cache(const char *seriesId) {
  SeriesSeasons *sc = find_series_cache(seriesId);
  if (sc) return sc;
  if (g_nseries_cache >= MAX_SERIES_CACHE) return NULL;
  sc = &g_series_cache[g_nseries_cache++];
  memset(sc, 0, sizeof *sc);
  wp_copy(sc->seriesId, sizeof sc->seriesId, seriesId);
  return sc;
}

static void eval_tv_seasons(const WpNode *nd, const SeriesSeasons *sc, WpMatch *mt) {
  if (!sc || !sc->fetched || sc->nSeasons <= 0) return;
  int owned = 0, watched = 0;
  for (int i = 0; i < sc->nSeasons; i++) {
    const JfSeasonInfo *s = &sc->seasons[i];
    if (s->missing) continue;
    if (nd->nSeasons > 0) {
      int wanted = 0;
      for (int k = 0; k < nd->nSeasons; k++) {
        if (nd->seasons[k] == s->index) { wanted = 1; break; }
      }
      if (!wanted) continue;
    } else if (s->index == 0) {
      continue; /* whole series skips Specials season 0, matching AFinity WatchPathRules */
    }
    int eps = s->episodes > 0 ? s->episodes : (s->played ? 1 : 0);
    int w = s->played ? eps : (s->unplayed >= 0 ? eps - s->unplayed : 0);
    if (w < 0) w = 0;
    if (w > eps) w = eps;
    owned += eps;
    watched += w;
  }
  mt->ownedEps = owned;
  mt->watchedEps = watched;
  if (owned == 0 && nd->nSeasons > 0) {
    /* Specific season requested, not present in library (e.g., virtual/missing season) */
    mt->status = WP_MISSING;
    mt->jfId[0] = 0;
    mt->poster[0] = 0;
    mt->backdrop[0] = 0;
    mt->progress = 0;
  } else if (owned == 0) {
    mt->progress = 0;
  } else if (watched >= owned) {
    mt->status = WP_WATCHED;
    mt->progress = 1.0f;
  } else if (watched > 0) {
    mt->status = WP_IN_PROGRESS;
    mt->progress = (float)watched / (float)owned;
  } else {
    mt->status = WP_OWNED;
    mt->progress = 0;
  }
}

static void recompute_pack_summary(WpPack *p) {
  int ri = wp_selected_route(p);
  if (ri < 0 || ri >= p->nRoutes) ri = 0;
  const WpRoute *rt = &p->routes[ri];

  p->ownedCount = 0;
  p->watchedCount = 0;
  p->totalInDefault = rt->nKeys;
  p->nextStopIdx = -1;
  p->heroPoster[0] = 0;
  p->heroBackdrop[0] = 0;
  p->nextTitle[0] = 0;

  int firstOwnedIdx = -1;
  for (int i = 0; i < rt->nKeys; i++) {
    int ni = rt->nodeIdx[i];
    const WpNode *nd = &p->nodes[ni];
    const WpMatch *mt = &p->matches[ni];
    if (mt->status != WP_MISSING) {
      p->ownedCount++;
      if (firstOwnedIdx < 0) firstOwnedIdx = ni;
      if (mt->status == WP_WATCHED) {
        p->watchedCount++;
      } else if (p->nextStopIdx < 0) {
        p->nextStopIdx = i;
        wp_copy(p->nextTitle, sizeof p->nextTitle, nd->title);
      }
      if (!p->heroBackdrop[0] && mt->backdrop[0]) {
        wp_copy(p->heroBackdrop, sizeof p->heroBackdrop, mt->backdrop);
      }
    }
  }

  /* Hero poster prefers the next unwatched owned stop, then falls back to first owned stop */
  if (p->nextStopIdx >= 0) {
    int ni = rt->nodeIdx[p->nextStopIdx];
    wp_copy(p->heroPoster, sizeof p->heroPoster, p->matches[ni].poster);
    if (p->matches[ni].backdrop[0]) wp_copy(p->heroBackdrop, sizeof p->heroBackdrop, p->matches[ni].backdrop);
  } else if (firstOwnedIdx >= 0) {
    wp_copy(p->heroPoster, sizeof p->heroPoster, p->matches[firstOwnedIdx].poster);
    if (p->matches[firstOwnedIdx].backdrop[0]) wp_copy(p->heroBackdrop, sizeof p->heroBackdrop, p->matches[firstOwnedIdx].backdrop);
    wp_copy(p->nextTitle, sizeof p->nextTitle, "All owned watched");
  }
}

static const char *pids_str(const cJSON *pids, const char *k1, const char *k2) {
  const char *v = js_str(pids, k1, "");
  return *v ? v : js_str(pids, k2, "");
}

void wp_match_items_json(const cJSON *itemsArr) {
  int cap = itemsArr && cJSON_IsArray(itemsArr) ? cJSON_GetArraySize(itemsArr) : 0;
  if (cap > MAX_JF_ITEMS) cap = MAX_JF_ITEMS;
  JfIndexItem *idx = cap > 0 ? calloc((size_t)cap, sizeof *idx) : NULL;
  int nIdx = 0;

  if (idx && itemsArr) {
    const cJSON *it = NULL;
    cJSON_ArrayForEach(it, itemsArr) {
      if (nIdx >= cap) break;
      if (!cJSON_IsObject(it)) continue;
      const char *type = js_str(it, "Type", "");
      int isTv = !strcmp(type, "Series") ? 1 : !strcmp(type, "Movie") ? 0 : -1;
      if (isTv < 0) continue;
      const char *id = js_str(it, "Id", "");
      if (!*id) continue;

      JfIndexItem *e = &idx[nIdx++];
      wp_copy(e->jfId, sizeof e->jfId, id);
      e->isTv = isTv;
      const cJSON *pids = js_obj(it, "ProviderIds");
      if (pids) {
        const char *tmdbS = pids_str(pids, "Tmdb", "tmdb");
        const char *imdbS = pids_str(pids, "Imdb", "imdb");
        const char *tvdbS = pids_str(pids, "Tvdb", "tvdb");
        if (*tmdbS) e->tmdb = atoi(tmdbS);
        if (*imdbS) wp_copy(e->imdb, sizeof e->imdb, imdbS);
        if (*tvdbS) e->tvdb = atoi(tvdbS);
      }
      const cJSON *ud = js_obj(it, "UserData");
      if (ud) {
        e->played = js_bool(ud, "Played", 0);
        e->posTicks = js_num(ud, "PlaybackPositionTicks", 0);
        e->pct = (float)(js_num(ud, "PlayedPercentage", 0) / 100.0);
      }
      const cJSON *bdt = js_arr(it, "BackdropImageTags");
      e->hasBackdrop = (bdt && cJSON_GetArraySize(bdt) > 0);
    }
  }

  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();

  for (int pi = 0; pi < g_npacks; pi++) {
    WpPack *p = &g_packs[pi];
    for (int ni = 0; ni < p->nNodes; ni++) {
      const WpNode *nd = &p->nodes[ni];
      WpMatch *mt = &p->matches[ni];
      memset(mt, 0, sizeof *mt);

      const JfIndexItem *found = NULL;
      if (nd->tmdb > 0) {
        for (int j = 0; j < nIdx; j++) {
          if (idx[j].isTv == nd->isTv && idx[j].tmdb == nd->tmdb) { found = &idx[j]; break; }
        }
      }
      if (!found && nd->imdb[0]) {
        for (int j = 0; j < nIdx; j++) {
          if (idx[j].isTv == nd->isTv && idx[j].imdb[0] && !strcasecmp(idx[j].imdb, nd->imdb)) { found = &idx[j]; break; }
        }
      }
      if (!found && nd->tvdb > 0) {
        for (int j = 0; j < nIdx; j++) {
          if (idx[j].isTv == nd->isTv && idx[j].tvdb == nd->tvdb) { found = &idx[j]; break; }
        }
      }

      if (!found) continue;

      wp_copy(mt->jfId, sizeof mt->jfId, found->jfId);
      build_img_url(srv, found->jfId, "Primary", "fillHeight=450&quality=90", tok, mt->poster, sizeof mt->poster);
      if (found->hasBackdrop) {
        build_img_url(srv, found->jfId, "Backdrop/0", "maxWidth=1280&quality=85", tok, mt->backdrop, sizeof mt->backdrop);
      }

      if (!nd->isTv) {
        if (found->played) {
          mt->status = WP_WATCHED;
          mt->progress = 1.0f;
        } else if (found->posTicks > 0 || found->pct > 0.01f) {
          mt->status = WP_IN_PROGRESS;
          mt->progress = found->pct > 0.01f ? found->pct : 0.1f;
        } else {
          mt->status = WP_OWNED;
          mt->progress = 0;
        }
      } else {
        mt->status = found->played ? WP_WATCHED : (found->posTicks > 0 ? WP_IN_PROGRESS : WP_OWNED);
        mt->progress = found->played ? 1.0f : (found->posTicks > 0 ? 0.15f : 0.0f);
        const SeriesSeasons *sc = find_series_cache(found->jfId);
        if (sc && sc->fetched) eval_tv_seasons(nd, sc, mt);
      }
    }
    recompute_pack_summary(p);
  }

  free(idx);
  g_wp_ver++;
}

static void reset_for_new_user(const char *sig) {
  wp_copy(g_user_sig, sizeof g_user_sig, sig);
  g_loaded = 0;
  g_fetching = 0;
  g_fetch_gen++;
  g_nseries_cache = 0;
  for (int i = 0; i < g_npacks; i++) {
    if (g_packs[i].matches && g_packs[i].nNodes > 0) {
      memset(g_packs[i].matches, 0, (size_t)g_packs[i].nNodes * sizeof(WpMatch));
    }
    recompute_pack_summary(&g_packs[i]);
  }
  g_wp_ver++;
}

static void on_wp_items(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len;
  unsigned gen = (unsigned)(uintptr_t)ud;
  if (gen != g_fetch_gen) return;
  g_fetching = 0;
  if (st < 200 || st >= 300) {
    fprintf(stderr, "[wp] library index fetch failed (HTTP %d)\n", st);
    return;
  }
  cJSON *j = net_json(b);
  const cJSON *items = js_arr(j, "Items");
  wp_match_items_json(items);
  net_json_free(j);
  g_loaded = 1;
  fprintf(stderr, "[wp] matched %d packs against Jellyfin library\n", g_npacks);
  app_refresh_boards();
}

void wp_refresh(void) {
  if (!g_npacks || !sb_signed_in()) return;
  char sig[384];
  user_sig(sig, sizeof sig);
  if (strcmp(sig, g_user_sig)) reset_for_new_user(sig);
  if (g_loaded || g_fetching) return;

  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv || !*srv || !uid || !*uid) return;

  char url[768], hdr[512];
  snprintf(url, sizeof url,
           "%s/Users/%s/Items?Recursive=true&IncludeItemTypes=Movie,Series"
           "&Fields=ProviderIds,UserData&EnableTotalRecordCount=false",
           srv, uid);
  jf_auth_header(hdr, sizeof hdr);
  g_fetching = 1;
  net_get_hdr(url, hdr, on_wp_items, (void *)(uintptr_t)g_fetch_gen);
}

void wp_refresh_force(void) {
  if (!g_npacks || !sb_signed_in()) return;
  char sig[384];
  user_sig(sig, sizeof sig);
  if (strcmp(sig, g_user_sig)) {
    reset_for_new_user(sig);
  } else {
    g_loaded = 0;
    for (int i = 0; i < g_nseries_cache; i++) g_series_cache[i].fetched = 0;
  }
  wp_refresh();
}

typedef struct {
  unsigned gen;
  char seriesId[SB_ID];
  char packId[48];
} SeasonReq;

static void on_wp_seasons(int st, const unsigned char *b, size_t len, void *ud) {
  (void)len;
  SeasonReq *req = ud;
  if (!req) return;
  if (req->gen != g_fetch_gen) { free(req); return; }

  SeriesSeasons *sc = find_series_cache(req->seriesId);
  if (sc) sc->fetching = 0;

  if (st >= 200 && st < 300 && sc) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items"), *s = NULL;
    sc->nSeasons = 0;
    cJSON_ArrayForEach(s, items) {
      if (sc->nSeasons >= MAX_SEASONS_PER_SERIES) break;
      if (!cJSON_IsObject(s)) continue;
      JfSeasonInfo *si = &sc->seasons[sc->nSeasons++];
      si->index = (int)js_num(s, "IndexNumber", 0);
      int eps = (int)js_num(s, "ChildCount", js_num(s, "RecursiveItemCount", 0));
      si->episodes = eps;
      const cJSON *udObj = js_obj(s, "UserData");
      si->played = udObj ? js_bool(udObj, "Played", 0) : 0;
      const cJSON *up = udObj ? cJSON_GetObjectItemCaseSensitive(udObj, "UnplayedItemCount") : NULL;
      si->unplayed = cJSON_IsNumber(up) ? up->valueint : -1;
      const char *loc = js_str(s, "LocationType", "");
      si->missing = !strcmp(loc, "Virtual");
    }
    sc->fetched = 1;
    net_json_free(j);

    for (int pi = 0; pi < g_npacks; pi++) {
      WpPack *p = &g_packs[pi];
      int touched = 0;
      for (int ni = 0; ni < p->nNodes; ni++) {
        if (!p->nodes[ni].isTv) continue;
        if (!strcmp(p->matches[ni].jfId, req->seriesId)) {
          eval_tv_seasons(&p->nodes[ni], sc, &p->matches[ni]);
          touched = 1;
        }
      }
      if (touched) recompute_pack_summary(p);
    }
    g_wp_ver++;
  }
  free(req);
}

void wp_fetch_seasons(const char *packId) {
  if (!packId || !*packId || !sb_signed_in()) return;
  const WpPack *p = wp_pack_get(packId);
  if (!p) return;
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv || !*srv || !uid || !*uid) return;

  for (int ni = 0; ni < p->nNodes; ni++) {
    const WpNode *nd = &p->nodes[ni];
    const WpMatch *mt = &p->matches[ni];
    if (!nd->isTv || !mt->jfId[0]) continue;
    SeriesSeasons *sc = get_or_add_series_cache(mt->jfId);
    if (!sc || sc->fetched || sc->fetching) continue;
    sc->fetching = 1;
    SeasonReq *req = calloc(1, sizeof *req);
    if (!req) { sc->fetching = 0; continue; }
    req->gen = g_fetch_gen;
    wp_copy(req->seriesId, sizeof req->seriesId, mt->jfId);
    wp_copy(req->packId, sizeof req->packId, p->id);
    char url[640], hdr[512];
    snprintf(url, sizeof url, "%s/Shows/%s/Seasons?userId=%s&Fields=ItemCounts", srv, mt->jfId, uid);
    jf_auth_header(hdr, sizeof hdr);
    net_get_hdr(url, hdr, on_wp_seasons, req);
  }
}

unsigned wp_version(void) { return g_wp_ver; }
int wp_pack_count(void) { return g_npacks; }
const WpPack *wp_pack_index(int i) { return (i >= 0 && i < g_npacks) ? &g_packs[i] : NULL; }
const WpPack *wp_pack_get(const char *id) {
  if (!id || !*id) return NULL;
  for (int i = 0; i < g_npacks; i++) if (!strcmp(g_packs[i].id, id)) return &g_packs[i];
  return NULL;
}

int wp_selected_route(const WpPack *p) {
  if (!p || p->nRoutes <= 0) return 0;
  char key[80];
  snprintf(key, sizeof key, "wpRoute_%s", p->id);
  const char *saved = store_get(key, "");
  if (saved && *saved) {
    for (int i = 0; i < p->nRoutes; i++) {
      if (!strcmp(p->routes[i].id, saved)) return i;
    }
  }
  return (p->defaultRoute >= 0 && p->defaultRoute < p->nRoutes) ? p->defaultRoute : 0;
}

void wp_select_route(const WpPack *p, int routeIdx) {
  if (!p || routeIdx < 0 || routeIdx >= p->nRoutes) return;
  char key[80];
  snprintf(key, sizeof key, "wpRoute_%s", p->id);
  store_set(key, p->routes[routeIdx].id);
  for (int i = 0; i < g_npacks; i++) {
    if (!strcmp(g_packs[i].id, p->id)) {
      recompute_pack_summary(&g_packs[i]);
      g_wp_ver++;
      break;
    }
  }
}

int wp_home_row(ItemList *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  int cnt = 0;
  for (int i = 0; i < g_npacks; i++) if (g_packs[i].ownedCount > 0) cnt++;
  if (!cnt) return 0;
  out->items = calloc((size_t)cnt, sizeof(Item));
  if (!out->items) return 0;

  for (int i = 0; i < g_npacks; i++) {
    const WpPack *p = &g_packs[i];
    if (p->ownedCount <= 0) continue;
    Item *it = &out->items[out->n++];
    snprintf(it->id, sizeof it->id, "wp:%s", p->id);
    wp_copy(it->type, sizeof it->type, "watchpath");
    wp_copy(it->name, sizeof it->name, p->name);
    wp_copy(it->poster, sizeof it->poster, p->heroPoster);
    wp_copy(it->background, sizeof it->background, p->heroBackdrop);
    snprintf(it->metaLine, sizeof it->metaLine, "%d/%d watched · %d in library",
             p->watchedCount, p->totalInDefault, p->ownedCount);
    if (p->nextStopIdx >= 0 && p->nextTitle[0]) {
      snprintf(it->description, sizeof it->description, "Next up: %s", p->nextTitle);
    } else {
      wp_copy(it->description, sizeof it->description, "Complete");
    }
    it->progress = p->totalInDefault > 0 ? (float)p->watchedCount / (float)p->totalInDefault : 0.0f;
  }
  out->total = out->n;
  return out->n;
}
