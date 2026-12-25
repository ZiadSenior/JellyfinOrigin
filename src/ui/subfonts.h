/* The subtitle fonts the viewer picks (Settings > Subtitles, the player's subtitle tray): Default (the app's own) and
   twenty Latin + fifteen Arabic fonts, drawn by the text engine where a line has every letter in them */
#ifndef SB_SUBFONTS_H
#define SB_SUBFONTS_H
#define SUBF_LAT_N 21
#define SUBF_AR_N  16
extern const char *const SUBF_LAT[SUBF_LAT_N]; /* [0] "Default" (translated where shown) */
extern const char *const SUBF_AR[SUBF_AR_N];   /* [0] "Default" (translated where shown) */
int subfont_lat(void);          /* the Latin choice 0-20 (subsFont) */
int subfont_ar(void);           /* the Arabic choice 0-15 (subsFontAr) */
int subfont_w(int weight);      /* that weight in the viewer's subtitle fonts */
#endif
