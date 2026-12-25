/* The subtitle fonts and style presets (see subfonts.h) */
#include "ui/subfonts.h"
#include "ui/text.h"
#include "core/store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
const char *const SUBF_LAT[SUBF_LAT_N] = {
  "Default", "Roboto", "Open Sans", "Noto Sans", "Lato", "Montserrat", "Source Sans 3", "Fira Sans", "Atkinson Hyperlegible", "Merriweather", "Roboto Slab",
  "Poppins", "Nunito", "Rubik", "Lexend", "PT Sans", "Work Sans", "DM Sans", "Quicksand", "Barlow", "Oswald"
};
const char *const SUBF_AR[SUBF_AR_N] = {
  "Default", "Noto Naskh", "Noto Kufi", "Cairo", "Tajawal", "Almarai", "Amiri", "IBM Plex Arabic", "Changa", "Readex Pro", "El Messiri",
  "Alexandria", "Vazirmatn", "Mada", "Baloo Bhaijaan 2", "Harmattan"
};
static int pick(const char *k, int n) { int i = atoi(store_get(k, "0")); return i < 0 || i >= n ? 0 : i; }
int subfont_lat(void) { return pick("subsFont", SUBF_LAT_N); }
int subfont_ar(void) { return pick("subsFontAr", SUBF_AR_N); }
int subfont_w(int weight) { return text_sub_weight(weight, subfont_lat(), subfont_ar()); }

const char *const SUBE_IDS[SUBE_N] = { "none", "drop", "raised", "depressed", "thin", "outline", "thick" };
const char *const SUBE_LABELS[SUBE_N] = { "None", "Drop shadow", "Raised", "Depressed", "Thin outline", "Outline", "Thick outline" };

const SubPreset SUB_PRESETS[SUBP_N] = {
  { "default",     "Default",     0,  0, "#ffffff", "outline",   "#000000", "0"   },
  { "netflix",     "Netflix",     1,  0, "#ffffff", "drop",      "#000000", "0"   },
  { "crunchyroll", "Crunchyroll", 3,  1, "#ffffff", "thick",     "#000000", "0"   },
  { "cinema",      "Cinema",      6,  0, "#ffe600", "outline",   "#000000", "0"   },
  { "boxed",       "Soft Box",    2,  0, "#ffffff", "none",      "#000000", ".6"  },
  { "opaque",      "Broadcast",   8,  0, "#ffffff", "none",      "#000000", "1"   },
  { "retro",       "Retro",       10, 0, "#ffe600", "depressed", "#000000", ".6"  },
  { "crisp",       "Crisp",       11, 1, "#ffffff", "raised",    "#000000", "0"   },
};

int subedge_index(void) {
  const char *v = store_get("subsEdge", "");
  if (v && *v) {
    for (int i = 0; i < SUBE_N; i++) if (!strcasecmp(SUBE_IDS[i], v)) return i;
  }
  /* Backwards compatibility with legacy subsOutline numeric value */
  const char *legacy = store_get("subsOutline", "2");
  if (!strcmp(legacy, "0")) return 0; /* none */
  if (!strcmp(legacy, "1")) return 4; /* thin */
  if (!strcmp(legacy, "3")) return 6; /* thick */
  return 5; /* outline */
}

const char *subedge_id(void) { return SUBE_IDS[subedge_index()]; }

int subpreset_match(void) {
  int fl = subfont_lat();
  int bold = !strcmp(store_get("subsBold", "false"), "true");
  const char *col = store_get("subsColor", "#ffffff");
  const char *edge = subedge_id();
  const char *ec = store_get("subsOutlineColor", "#000000");
  const char *bg = store_get("subsBgStyle", "0");
  for (int i = 0; i < SUBP_N; i++) {
    const SubPreset *p = &SUB_PRESETS[i];
    if (fl == p->fontLat && bold == p->bold &&
        !strcasecmp(col, p->color) &&
        !strcasecmp(edge, p->edge) &&
        (!strcmp(edge, "none") || !strcasecmp(ec, p->edgeColor)) &&
        !strcmp(bg, p->bg)) {
      return i;
    }
  }
  return -1;
}

void subpreset_apply(const char *id) {
  if (!id || !*id) return;
  for (int i = 0; i < SUBP_N; i++) {
    const SubPreset *p = &SUB_PRESETS[i];
    if (strcasecmp(p->id, id)) continue;
    char fb[8];
    snprintf(fb, sizeof fb, "%d", p->fontLat);
    store_set("subsPreset", p->id);
    store_set("subsFont", fb);
    store_set("subsBold", p->bold ? "true" : "false");
    store_set("subsColor", p->color);
    store_set("subsEdge", p->edge);
    store_set("subsOutline", !strcmp(p->edge, "none") ? "0" : !strcmp(p->edge, "thin") ? "1" : !strcmp(p->edge, "thick") ? "3" : "2");
    store_set("subsOutlineColor", p->edgeColor);
    store_set("subsBgStyle", p->bg);
    return;
  }
}
