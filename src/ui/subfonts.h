/* The subtitle fonts and style presets the viewer picks (Settings > Player Studio, the player's subtitle tray):
   Default (the app's own) plus twenty Latin and fifteen Arabic fonts, drawn by the text engine. */
#ifndef SB_SUBFONTS_H
#define SB_SUBFONTS_H
#define SUBF_LAT_N 21
#define SUBF_AR_N  16
extern const char *const SUBF_LAT[SUBF_LAT_N]; /* [0] "Default" (translated where shown) */
extern const char *const SUBF_AR[SUBF_AR_N];   /* [0] "Default" (translated where shown) */
int subfont_lat(void);          /* the Latin choice 0-20 (subsFont) */
int subfont_ar(void);           /* the Arabic choice 0-15 (subsFontAr) */
int subfont_w(int weight);      /* that weight in the viewer's subtitle fonts */

/* Streaming-style subtitle presets & edge styles (shared by player.c, pstudio.c, settings.c) */
#define SUBP_N 8
#define SUBE_N 7
typedef struct {
  const char *id;
  const char *label;
  int fontLat;
  int bold;
  const char *color;
  const char *edge;
  const char *edgeColor;
  const char *bg;
} SubPreset;
extern const SubPreset SUB_PRESETS[SUBP_N];
extern const char *const SUBE_IDS[SUBE_N];
extern const char *const SUBE_LABELS[SUBE_N];
int  subedge_index(void);       /* 0..SUBE_N-1 (migrates legacy subsOutline if subsEdge is unset) */
const char *subedge_id(void);
int  subpreset_match(void);     /* 0..SUBP_N-1 if current settings match a preset, -1 for Custom */
void subpreset_apply(const char *id);
#endif
