/* The subtitle fonts (see subfonts.h) */
#include "ui/subfonts.h"
#include "ui/text.h"
#include "core/store.h"
#include <stdlib.h>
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
