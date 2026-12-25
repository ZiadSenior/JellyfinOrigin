/* Curated franchise watch orders matched against the user's Jellyfin library
   (pack schema & data attributed to MakD/AFinity [GPL-3.0] and tjklint/jellyfin-doomsday). */
#ifndef SB_WATCHPATH_H
#define SB_WATCHPATH_H
#include <stdint.h>
#include "core/stremio.h"

enum { WP_MISSING = 0, WP_OWNED = 1, WP_IN_PROGRESS = 2, WP_WATCHED = 3 };

typedef struct {
  char key[64];
  char title[160];
  char group[64];
  char imdb[20];
  int tmdb;
  int tvdb;
  int isTv;
  int year;
  int seasons[16];
  int nSeasons;
} WpNode;

typedef struct {
  char jfId[SB_ID];
  char poster[512];
  char backdrop[512];
  int status;
  int ownedEps;
  int watchedEps;
  float progress;
} WpMatch;

typedef struct {
  char id[48];
  char name[96];
  char description[320];
  int nodeIdx[256];
  int nKeys;
} WpRoute;

typedef struct {
  char id[48];
  char name[96];
  char shortName[64];
  char category[32];
  int popularity;
  uint32_t accent;
  WpNode *nodes;
  WpMatch *matches;
  int nNodes;
  WpRoute *routes;
  int nRoutes;
  int defaultRoute;
  int ownedCount;
  int watchedCount;
  int totalInDefault;
  int nextStopIdx;
  char heroPoster[512];
  char heroBackdrop[512];
  char nextTitle[160];
} WpPack;

void wp_init(const char *assetDir);
void wp_refresh(void);
void wp_refresh_force(void);
void wp_fetch_seasons(const char *packId);
unsigned wp_version(void);
int wp_pack_count(void);
const WpPack *wp_pack_index(int i);
const WpPack *wp_pack_get(const char *id);
int wp_selected_route(const WpPack *p);
void wp_select_route(const WpPack *p, int routeIdx);
int wp_home_row(ItemList *out);

/* Populates matches/summaries from a Jellyfin Items array (exposed for host unit tests). */
void wp_match_items_json(const cJSON *itemsArr);
#endif
