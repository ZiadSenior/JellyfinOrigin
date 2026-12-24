#include "core/taste.h"
/* Settings: one grid 1600 wide, the categories as plain rows on the left (grouped by task, Log out on its own at
   the end), the focused category's settings on a see-through panel beside them; one accent highlight glides from
   row to row; switches flip with OK, choices drill in (the settings slide out to the left, the choices come in
   from the right); the accent blobs drift behind (app.c, shared with Search); a key-hint bar at the bottom. */
#include "screens/settings.h"
#include "screens/whos.h"
#include "core/jellyfin.h"
#include "core/syncplay.h"
#include "core/stremio.h"
#include "core/profiles.h"
#include "ui/face.h"
#include "screens/homeedit.h"
#include "screens/pstudio.h"
#include "screens/board.h"
#include "platform/plat.h"
#include "core/prevspike.h"
#include "ui/subfonts.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/store.h"
#include "core/json.h"
#include "core/best.h"
#include "ui/glass.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/prompts.h"
#include "ui/sound.h"
#include "ui/orbs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "core/hit.h"
#include "core/tmdb.h"
#include "core/discord.h"
#include "screens/revpanel.h"
#include "ui/qrcard.h"
#include "core/update.h"
#include "screens/logcard.h"
#include "screens/welcome.h"
#include "ui/qr.h"
#include "ui/support.h"
#define LOOK_H 300.0f
#define ACCT_H 150.0f
static int wnBtn; /* About: What's new, beside the update pill, has the focus (Up from the first row) */
#include "ui/img.h"

typedef struct { const char *v, *lb; } Opt;
typedef struct { char k[160]; char lb[96], ds[200]; const Opt *opts; int nopts; const char *d; int action, info, raw, off, sub, danger, multi; Opt dyn[40]; char dynS[40][64]; } Setting; /* off: greyed, not selectable; danger: an ending (Disconnect), as Log out: under a line, in its red, with its mark */
typedef struct { const char *g, *lb, *ic, *ds; const char *prev; Setting *opts; int n; int out, go; } Cat; /* go: the tab is the button (1 the player's customising, 2 Home's), its page a big picture of it playing */
static const Opt OO[] = { { "true", "On" }, { "false", "Off" } };
static const Opt PWO[] = { { "false", "Off" }, { "50", "50%" }, { "60", "60%" }, { "70", "70%" }, { "80", "80%" }, { "90", "90%" }, { "100", "100%" } }; /* (previews before playing: how much of the film first) */
static const Opt UIVOL[] = { { "5", "5%" }, { "10", "10%" }, { "15", "15%" }, { "20", "20%" }, { "25", "25%" }, { "30", "30%" }, { "35", "35%" }, { "40", "40%" } }; /* (interface sounds: fine steps, never loud) */
static const Opt SVOL[] = { { "10", "10%" }, { "20", "20%" }, { "30", "30%" }, { "40", "40%" }, { "50", "50%" }, { "60", "60%" }, { "70", "70%" }, { "80", "80%" }, { "90", "90%" }, { "100", "100%" } };
static const Opt LANG_OPTS[] = { { "", "Off" }, { "eng", "English" }, { "ara", "Arabic" }, { "fre", "French" }, { "spa", "Spanish" }, { "spl", "Spanish (LA)" }, { "ger", "German" }, { "ita", "Italian" }, { "por", "Portuguese" }, { "pob", "Portuguese (BR)" }, { "rus", "Russian" }, { "tur", "Turkish" }, { "pol", "Polish" }, { "dut", "Dutch" }, { "gre", "Greek" }, { "rum", "Romanian" }, { "swe", "Swedish" }, { "heb", "Hebrew" }, { "hin", "Hindi" }, { "jpn", "Japanese" }, { "kor", "Korean" }, { "chi", "Chinese" }, { "zht", "Chinese (traditional)" },
  /* every other language the subtitles know, by name */
  { "alb", "Albanian" }, { "arm", "Armenian" }, { "baq", "Basque" }, { "ben", "Bengali" }, { "bos", "Bosnian" }, { "bul", "Bulgarian" }, { "cat", "Catalan" }, { "hrv", "Croatian" }, { "cze", "Czech" }, { "dan", "Danish" }, { "est", "Estonian" }, { "fin", "Finnish" },
  { "glg", "Galician" }, { "geo", "Georgian" }, { "hun", "Hungarian" }, { "ice", "Icelandic" }, { "ind", "Indonesian" }, { "kur", "Kurdish" }, { "lav", "Latvian" }, { "lit", "Lithuanian" }, { "mac", "Macedonian" }, { "may", "Malay" }, { "mal", "Malayalam" },
  { "mon", "Mongolian" }, { "nor", "Norwegian" }, { "per", "Persian" }, { "srp", "Serbian" }, { "sin", "Sinhala" }, { "slo", "Slovak" }, { "slv", "Slovenian" }, { "tgl", "Tagalog" }, { "tam", "Tamil" }, { "tel", "Telugu" }, { "tha", "Thai" }, { "ukr", "Ukrainian" }, { "urd", "Urdu" }, { "vie", "Vietnamese" } };
#define NLANGOPTS ((int)(sizeof LANG_OPTS / sizeof LANG_OPTS[0]))
static const Opt SKIPO[] = { { "auto", "Auto" }, { "show", "Show" }, { "off", "Off" } }; /* the intro / recap button: skips by itself, waits for OK, or none */
static const Opt CLOCKO[] = { { "24", "24-hour (15:30)" }, { "12", "12-hour (3:30 PM)" } };
static const Opt SEEK[] = { { "5", "5s" }, { "10", "10s" }, { "15", "15s" }, { "20", "20s" }, { "30", "30s" } };
static const Opt DTSM[] = { { "auto", "Auto" }, { "convert", "Convert" }, { "off", "Off" } }; /* DTS sound: found out by playing, always converted, or left to the TV */
static const Opt ASPECT[] = { { "fit", "Original" }, { "fill", "Fill the screen" }, { "zoom", "Zoom" } };
static const Opt SIZES[] = { { "0", "72%" }, { "1", "80%" }, { "2", "100%" }, { "3", "120%" }, { "4", "140%" }, { "5", "160%" }, { "6", "180%" }, { "7", "200%" }, { "8", "225%" }, { "9", "250%" }, { "10", "300%" } };
static const Opt COLORS[] = { { "#ffffff", "White" }, { "#ffe600", "Yellow" }, { "#00e5ff", "Cyan" } };
static const Opt OUTL[] = { { "#000000", "Black" }, { "#ffffff", "White" } };
static const Opt SPOILO[] = { { "off", "Off" }, { "blur", "Blur pictures" }, { "hide", "Blur pictures and text" } };
static const Opt BGS[] = { { "0", "None" }, { "1", "Solid" }, { ".6", "Transparent" } };
static const Opt ASSO[] = { { "styled", "Styled" }, { "plain", "Plain" } };
static const Opt SS_OPTS[] = { { "0", "Off" }, { "1", "1 min" }, { "2", "2 min" }, { "5", "5 min" }, { "10", "10 min" } };
static const Opt ACCENT_OPTS[] = { { "logo", "From the logo" }, { "adaptive", "From the artwork" }, { "purple", "Purple" }, { "violet", "Violet" }, { "fuchsia", "Fuchsia" }, { "pink", "Pink" }, { "rose", "Rose" }, { "red", "Red" }, { "orange", "Orange" }, { "amber", "Amber" }, { "gold", "Gold" }, { "lime", "Lime" }, { "green", "Green" }, { "emerald", "Emerald" }, { "teal", "Teal" }, { "cyan", "Cyan" }, { "sky", "Sky" }, { "blue", "Blue" }, { "indigo", "Indigo" }, { "graphite", "Graphite" } };
static const Opt TRP[] = { { "bg", "Behind Home" }, { "card", "In the poster" } };
/* Appearance's keys, their choices and defaults: the one list Settings and the Appearance studio on Home (screens/board.c) both read */
static const struct { const char *k; const Opt *o; int n; const char *d; } LOOK[] = { { "accent", ACCENT_OPTS, 20, "logo" }, { "ssDelay", SS_OPTS, 5, "5" }, { "clockFormat", CLOCKO, 2, "24" },
  { "spoilers", SPOILO, 3, "off" }, { "bgTrailer", OO, 2, "true" }, { "trailerPlace", TRP, 2, "bg" }, { "bgTrailerVol", SVOL, 10, "70" } };
static const char *look_def(const char *k) { for (size_t i = 0; i < sizeof LOOK / sizeof LOOK[0]; i++) if (!strcmp(LOOK[i].k, k)) return LOOK[i].d; return ""; }
int settings_choices(const char *k, const char **v, const char **lb, int max) { for (size_t i = 0; i < sizeof LOOK / sizeof LOOK[0]; i++) if (!strcmp(LOOK[i].k, k)) { int n = LOOK[i].n < max ? LOOK[i].n : max; for (int j = 0; j < n; j++) { if (v) v[j] = LOOK[i].o[j].v; if (lb) lb[j] = LOOK[i].o[j].lb; } return n; } return 0; }
const char *settings_look_default(const char *k) { return look_def(k); }
static const Opt NC[] = { { "large", "Large" }, { "compact", "Compact" } }, BR[] = { { "100", "100%" }, { "80", "80%" }, { "60", "60%" }, { "40", "40%" } };
/* the player's choices for one of its keys, as Settings lists them, and its default (the Player studio reads them here) */
int settings_player_choices(const char *k, const char **v, const char **lb, int max, const char **def) {
  static const struct { const char *k; const Opt *o; int n; const char *d; } PL[] = { { "seekStep", SEEK, 5, "10" }, { "aspectMode", ASPECT, 3, "fit" }, { "skipIntro", SKIPO, 3, "auto" }, { "nextCard", NC, 2, "large" },
    { "subtitleSize", SIZES, 11, "2" }, { "subsColor", COLORS, 3, "#ffffff" }, { "subsOutlineColor", OUTL, 2, "#000000" }, { "subsBgStyle", BGS, 3, "0" }, { "subsBright", BR, 4, "100" }, { "subsAssStyle", ASSO, 2, "styled" }, { "seekPreviews", OO, 2, "true" }, { "showChapters", OO, 2, "true" }, { "seekPreviewsWait", PWO, 7, "80" } };
  for (size_t i = 0; i < sizeof PL / sizeof PL[0]; i++) if (!strcmp(PL[i].k, k)) { int n = PL[i].n < max ? PL[i].n : max; for (int j = 0; j < n; j++) { if (v) v[j] = PL[i].o[j].v; if (lb) lb[j] = PL[i].o[j].lb; } if (def) *def = PL[i].d; return n; }
  if (def) *def = ""; return 0; }
static int lookList, openLookList; /* Appearance as the plain list (else two rows: Home Studio, All options as a list) */
#define NCAT 12
#define MAXROWS 48
static Setting profS[PROF_MAX + 2]; /* Profiles: each one (its editor), Add, Ask at start (screens/whos.c) */
static Setting lookAcc, lookB[4], playBase[17], playS[13], audS[6], lookS[10], langS[44], langOpt, jfS[8], dcS[10], acctS[1], supS[10];
static Cat cats[NCAT]; static int ncat;

/* the layout, in the web's pixels: the grid is centred, 1600 wide, 150 from the top */
#define WX 160.0f            /* the grid's left edge */
#define WY 150.0f
#define CATW 500.0f          /* the categories */
#define COLH 810.0f          /* both columns end 120 above the bottom */
#define PNX (WX + 560)       /* the panel */
#define PNW 1040.0f
#define CLX (PNX + 30)       /* inside its padding */
#define CLY (WY + 34)
#define CLW 980.0f
#define CLH (COLH - 34)
#define PKY (WY + 98)        /* the choices under their heading */
#define PKH (COLH - 98)
#define ROWGAP 4.0f
#define HEADH 46.0f          /* the heading of the panel: 38 px on a 46 px line, 18 under it */

/* the focus highlight: one pill per column that glides between rows (rows of different heights) and fades its colour */
typedef struct { Tween y, h, a, in; int on; uint32_t from, to; Timer1 ct, pr; } Hl;
/* what a row of settings animates by itself: a switch's knob and track, a value sliding in, its words fading in */
typedef struct { Tween swK, swC, dy; double vAt; int vDir; double txAt; unsigned hash, kh; float dotP; int dotOn; Tween fk; } RowA; /* fk: how focused it is (0..1, eased): its colours turn with the highlight, never at once */ /* dotP: where the value's dots stand (gliding to the chosen one) */ /* kh: whose row it is (its key): the state follows the row when rows come and go; dy: its glide to a new place */
static struct {
  int zone; /* 0 cats, 1 opts, 2 pick */ int cat, idx, pick, shown; char acct[200]; Nudge nudge;
  Hl hc, ho, hp; Tween catsY, optsY, pickY, pkA, pkX, loA;
  double enterAt, optsAt, pickAt, keysAt; int optsDir, keysZone;
  /* the layout (measured when something changes, never per frame) */
  int dirty; float catY[NCAT], grpY[NCAT], catsH; int catK[NCAT], grpK[NCAT], gap[NCAT];
  float optY[MAXROWS], optH[MAXROWS], optTot, prevH; int optN, optN0; RowA ra[MAXROWS]; int raShown;
} S;
static void set_s(Setting *s, const char *k, const char *lb, const char *ds, const Opt *o, int n, const char *d) { memset(s, 0, sizeof *s); snprintf(s->k, sizeof s->k, "%s", k); snprintf(s->lb, sizeof s->lb, "%s", lb); snprintf(s->ds, sizeof s->ds, "%s", ds ? ds : ""); s->opts = o; s->nopts = n; s->d = d; }
static void set_act(Setting *s, const char *k, const char *lb, const char *ds) { set_s(s, k, lb, ds, NULL, 0, ""); s->action = 1; }
static const Opt JF_BITRATE[] = {
  { "120000000", "Auto (120 Mbps)" },
  { "40000000", "40 Mbps" },
  { "20000000", "20 Mbps" },
  { "10000000", "10 Mbps" },
  { "4000000", "4 Mbps" },
};
static const Opt JF_PLAYMODE[] = {
  { "auto", "Direct Play (fallback HLS)" },
  { "transcode", "Force Transcode (HLS)" },
};
static const Opt OS_LANG_OPTS[16] = {
  { "eng", "English" }, { "ara", "Arabic" }, { "spa", "Spanish" }, { "fre", "French" },
  { "ger", "German" }, { "ita", "Italian" }, { "por", "Portuguese" }, { "tur", "Turkish" },
  { "dut", "Dutch" }, { "rus", "Russian" }, { "jpn", "Japanese" }, { "kor", "Korean" },
  { "chi", "Chinese" }, { "hin", "Hindi" }, { "pol", "Polish" }, { "swe", "Swedish" }
};
static int os_lang_has(const char *csv, const char *code) {
  if (!csv || !*csv || !code || !*code) return 0;
  size_t cl = strlen(code);
  const char *p = csv;
  while (*p) {
    while (*p == ',' || *p == ' ') p++;
    const char *e = strchr(p, ',');
    size_t n = e ? (size_t)(e - p) : strlen(p);
    while (n && p[n - 1] == ' ') n--;
    if (n == cl && !strncmp(p, code, cl)) return 1;
    if (!e) break;
    p = e + 1;
  }
  return 0;
}
static char spLabels[40][96];
static void jf_sp_fill(Setting *s) {
  int n = 0;
  if (syncplay_in_group()) {
    snprintf(s->dynS[n], 64, "__sp_leave");
    snprintf(spLabels[n], 96, "%s: %s", T("Leave group"),
             syncplay_group_name()[0] ? syncplay_group_name() : "Group");
    s->dyn[n].v = s->dynS[n]; s->dyn[n].lb = spLabels[n]; n++;
  } else {
    snprintf(s->dynS[n], 64, "__sp_create");
    snprintf(spLabels[n], 96, "%s", T("Create new group"));
    s->dyn[n].v = s->dynS[n]; s->dyn[n].lb = spLabels[n]; n++;
  }
  snprintf(s->dynS[n], 64, "__sp_refresh");
  snprintf(spLabels[n], 96, "%s", T("Refresh groups"));
  s->dyn[n].v = s->dynS[n]; s->dyn[n].lb = spLabels[n]; n++;
  SpGroup gs[16]; int ng = syncplay_groups(gs, 16);
  for (int i = 0; i < ng && n < 40; i++) {
    if (syncplay_in_group() && !strcmp(gs[i].groupId, syncplay_group_id())) continue;
    snprintf(s->dynS[n], 64, "%s", gs[i].groupId);
    snprintf(spLabels[n], 96, "%s  (%d · %s)",
             gs[i].groupName[0] ? gs[i].groupName : gs[i].groupId,
             gs[i].nParticipants, gs[i].state[0] ? gs[i].state : "Idle");
    s->dyn[n].v = s->dynS[n]; s->dyn[n].lb = spLabels[n]; n++;
  }
  s->opts = s->dyn; s->nopts = n;
}
static int jf_opts(void) {
  int n = 0;
  const char *srv = jf_server_url();
  set_s(&jfS[n], "__jfSrv", "Server", srv && *srv ? srv : "Not connected", NULL, 0, "");
  jfS[n].info = 1; jfS[n].raw = 1; n++;
  set_s(&jfS[n++], "jfMaxBitrate", "Max streaming bitrate", "Limit network bitrate (triggers HLS transcode above this)", JF_BITRATE, 5, "120000000");
  set_s(&jfS[n++], "jfPlayMode", "Playback mode", "Direct Play uses original codecs when supported by TV", JF_PLAYMODE, 2, "auto");
  set_s(&jfS[n++], "showNetSpeed", "Network speed on seek bar", "Show live download speed (MB/s) above the seek bar", OO, 2, "true");
  set_s(&jfS[n], "osLangs", "OpenSubtitles languages", "Choose which languages appear in the OpenSubtitles tab", OS_LANG_OPTS, 16, "eng,ara");
  jfS[n++].multi = 1;
  set_s(&jfS[n], "__jfSyncPlay", "SyncPlay", "Watch together in sync with other Jellyfin clients", NULL, 0, "");
  jf_sp_fill(&jfS[n++]);
  set_act(&jfS[n++], "__jfSync", "Refresh libraries now", "Sync libraries, Continue Watching and Favorites from Jellyfin");
  return n;
}
static const Opt DC_DISPLAY[] = {
  { "app", "Jellyfin Origin" },
  { "title", "Media title" },
};
static int dc_opts(void) {
  int n = 0;
  char st[200];
  discord_status_text(st, sizeof st);
  set_s(&dcS[n], "__dcStatus", "Status", st, NULL, 0, "");
  dcS[n].info = 1; dcS[n].raw = 1; n++;
  set_act(&dcS[n++], "__dcAuth",
          discord_signed_in() ? "Change Discord account (QR)" : "Sign in via QR code",
          "Scan with your phone to link your Discord token (stays on this TV)");
  set_s(&dcS[n++], "discordEnabled", "Enable Discord RPC", "Show what you are watching on your Discord profile", OO, 2, "true");
  set_s(&dcS[n++], "discordShowPaused", "Show when paused", "Keep presence visible with a Paused badge while paused", OO, 2, "true");
  set_s(&dcS[n++], "discordShowTimestamps", "Show progress bar", "Show elapsed and remaining time on Discord", OO, 2, "true");
  set_s(&dcS[n++], "discordShowArtwork", "Show artwork", "Display movie/show poster and app icon on Discord", OO, 2, "true");
  set_s(&dcS[n++], "discordStatusDisplay", "Status text", "Show Jellyfin Origin or the movie/show title in Discord member lists", DC_DISPLAY, 2, "app");
  set_act(&dcS[n++], "__dcTest", "Send test presence (30s)", "Send a sample Watching card to Discord for 30 seconds to verify setup");
  if (discord_signed_in()) {
    set_act(&dcS[n], "__dcSignOut", "Sign out of Discord", "");
    dcS[n++].danger = 1;
  }
  return n;
}
static void set_count(const Setting *opts, int n);
static void on_dc_qr_done(int ok, void *ud) {
  (void)ud;
  set_count(dcS, dc_opts());
  S.dirty = 1;
  if (ok) {
    char m[200];
    snprintf(m, sizeof m, "Discord connected: %s", discord_user_name()[0] ? discord_user_name() : "Signed in");
    toast(m, 2600, NULL);
  }
}
/* Language's page is the list itself: every language a row in its own words (Auto with the TV's), the one in use
   ticked, OK on one switches to it (the app redrawn in it, in the same place) */
static int lang_opts(void) {
  int n = 0;
  for (int i = 0; i < langOpt.nopts && n < 42; i++) { Setting *s = &langS[n++]; char k[24], lb[96]; snprintf(k, sizeof k, "__lang:%s", langOpt.opts[i].v);
    if (!strcmp(langOpt.opts[i].v, "auto")) snprintf(lb, sizeof lb, "%s", T1("Auto ({lang})", "lang", i18n_lang_name(i18n_tv_lang()))); else snprintf(lb, sizeof lb, "%s", langOpt.opts[i].lb);
    set_act(s, k, lb, ""); s->raw = 1; }
  return n;
}
static void play_layout(void);
static int iUsb = 0;
static unsigned aboutSeen;
/* Settings > Profiles: the profiles and Add as cards, 4 to a row (the face, the name, a lock or "in use" mark), then
   Ask at start as a row */
#define PC_COLS 4
#define PC_H 236.0f
#define PC_GAP 16.0f
static float pcFx[PROF_MAX + 2], pcFy[PROF_MAX + 2], pcFd[PROF_MAX + 2]; /* (where each card's face was drawn, on the screen: the editor's grows out of it) */
static int is_pcard(const Setting *o) { return !strncmp(o->k, "__prof", 6) && strcmp(o->k, "__profAsk"); }
static float pc_w(void) { return (CLW - 48 - (PC_COLS - 1) * PC_GAP) / PC_COLS; }
static float pc_x(float clx, int i) { int c = i % PC_COLS; if (app_rtl()) c = PC_COLS - 1 - c; return clx + 24 + c * (pc_w() + PC_GAP); }
static int prof_opts(void) { int n = 0;
  for (int i = 0; i < profiles_count(); i++) { const Profile *p = profiles_at(i); char k[40]; snprintf(k, sizeof k, "__prof:%s", p->id); set_act(&profS[n], k, p->name[0] ? p->name : "\xe2\x80\xa2", ""); profS[n].raw = 1; n++; }
  if (profiles_count() < PROF_MAX) set_act(&profS[n++], "__profAdd", "Add", "");
  if (profiles_on()) set_s(&profS[n++], "__profAsk", "Ask at start", "", OO, 2, "true");
  return n; }
static int about_opts(void) {
  int n = 0; aboutSeen = update_serial();
  set_act(&supS[n++], "__logs", "Report a bug / Share logs", "");
  { extern int crashrep_available(void); if (crashrep_available()) { extern int crashrep_summaries_built(void); int sm = crashrep_summaries_built(); set_s(&supS[n++], "crashReports", sm ? "Send crash and device reports" : "Send crash reports", "", OO, 2, sm ? "true" : "false"); } }
  set_s(&supS[n++], "nerdStats", "Stats for nerds", "", OO, 2, "false");
  return n;
}
static void set_count(const Setting *opts, int n) { for (int i = 0; i < ncat; i++) if (cats[i].opts == opts) { cats[i].n = n; if (S.cat == i && S.idx >= n) S.idx = n > 0 ? n - 1 : 0; } }
static void play_layout(void) {
  int on = strcmp(store_get("bgTrailer", "true"), "false") != 0, n = 0;
  playS[n++] = playBase[4]; if (best_on() && !home_rows_only()) playS[n++] = playBase[15]; playS[n++] = playBase[1]; { const TvCaps *tc = best_caps(); if (tc && tc->dv) playS[n++] = playBase[7]; }
  set_count(playS, n);
  if (home_edit_available() && !lookList) {
    n = 0; set_act(&lookS[n++], "__homeEdit", home_rows_only() ? "Arrange rows" : "Home Studio", home_rows_only() ? "" : "Change how Home looks, on Home itself"); set_act(&lookS[n++], "__lookList", "All options as a list", "");
    for (int i = 0; i < ncat; i++) if (cats[i].opts == lookS) cats[i].prev = NULL; set_count(lookS, n); }
  else { n = 1; lookS[0] = lookAcc; for (int i = 0; i < 3; i++) lookS[n++] = lookB[i];
    lookS[n++] = playBase[3]; if (on) { if (!home_rows_only()) lookS[n++] = lookB[3]; lookS[n++] = playBase[6]; }
    for (int i = 0; i < ncat; i++) if (cats[i].opts == lookS) cats[i].prev = "look"; set_count(lookS, n); }
  set_count(jfS, jf_opts());
  set_count(dcS, dc_opts());
  set_count(supS, about_opts());
  set_count(audS, strcmp(store_get("uiSound", "true"), "false") ? 6 : 5);
}
static void caps_known(const TvCaps *c, void *ud) { (void)c; (void)ud; play_layout(); S.dirty = 1; }
static void build(void) {
  set_s(&playBase[0], "seekStep", "Seek step", "How far Left / Right jumps in the player", SEEK, 5, "10");
  set_s(&playBase[1], "bingeWatch", "Auto-play next episode", "When an episode ends, the next one starts", OO, 2, "true");
  { set_s(&playBase[12], "nextCard", "Next episode card", "Compact: a smaller picture and no summary, more of the film shows", NC, 2, "large"); }
  set_s(&playBase[9], "showChapters", "Chapters", "", OO, 2, "true");
  prev_available(); /* (its library looked at in the background now, so the row is there when Settings opens) */
  set_s(&playBase[10], "seekPreviews", "Previews on the seek bar", "Pictures from the film over the bar as you move through it. Off: none are made", OO, 2, "true"); /* the file's chapters on the seek bar and in the seek pill */
  set_s(&playBase[11], "seekPreviewsWait", "Load previews before playing", "The film starts once this much of it has its previews; OK starts it at once", PWO, 7, "80"); playBase[11].sub = 1;
  set_s(&playBase[8], "skipIntro", "Skip intro and recap", "Auto skips by itself after a moment; Show waits for OK; Off shows nothing", SKIPO, 3, "auto");
  set_s(&playBase[2], "aspectMode", "Picture size", "Original, fill the screen or zoom", ASPECT, 3, "fit");
  set_s(&playBase[3], "bgTrailer", "Trailers on Home", "A title's trailer plays once you rest on it a moment", OO, 2, look_def("bgTrailer"));
  set_s(&lookB[3], "trailerPlace", "Where", "Behind Home fills the screen; In the poster grows the poster you rest on", TRP, 2, look_def("trailerPlace")); lookB[3].sub = 1;
  set_s(&playBase[4], "autoBest", "Play the best stream automatically", "", OO, 2, "false");
  set_s(&playBase[15], "playFromHome", "Play from Home", "OK on a poster starts it at once; hold OK for its page", OO, 2, "false"); playBase[15].sub = 1;
  set_s(&playBase[7], "dv7Convert", "Dolby Vision for Blu-ray copies", "Their picture is converted on this TV so it shows in Dolby Vision, not HDR10", OO, 2, "true");
  set_s(&playBase[6], "bgTrailerVol", "Volume", "The sound comes up softly to this level", SVOL, 10, look_def("bgTrailerVol")); playBase[6].sub = 1; /* (shown right under the trailers while they are on: play_layout; drawn as theirs, set in) */
  /* the subtitle languages, beside the audio one (how subtitles look: Player Studio) */
  set_s(&audS[1], "subsLang", "Default subtitles", "Chosen by itself when a film starts", LANG_OPTS, NLANGOPTS, "eng");
  { static const Opt SM[] = { { "all", "All subtitles" }, { "forced", "Forced only" } };
    set_s(&audS[2], "subsMode", "Subtitle preference", "Forced only: just the lines in another language and the signs, from a forced track", SM, 2, "all"); }
  if (!store_get("subsPosPct", "")[0]) { static const int OLD[6] = { 3, 8, 13, 18, 23, 28 }; int i = atoi(store_get("subsPosition", "1")); char b[8]; snprintf(b, sizeof b, "%d", OLD[i < 0 || i > 5 ? 1 : i]); store_set("subsPosPct", b); }
  { static Opt AUDO[NLANGOPTS]; AUDO[0].v = "orig"; AUDO[0].lb = "Original"; for (int i = 1; i < NLANGOPTS; i++) AUDO[i] = LANG_OPTS[i];
    if (!store_get("audOrigDone", NULL)) { if (strcmp(store_get("enableDefaultAudioTrack", "false"), "true")) store_set("defaultAudioTrack", "orig"); store_set("audOrigDone", "1"); }
    set_s(&audS[0], "defaultAudioTrack", "Default audio language", "", AUDO, NLANGOPTS, "orig"); }
  set_s(&audS[3], "dtsMode", "DTS sound", "Auto finds out what this TV plays. Convert if you are not sure. Off leaves it to the TV", DTSM, 3, "auto");
  set_s(&audS[4], "uiSound", "Interface sounds", "A soft click as you move between titles", OO, 2, "true");
  { int v = atoi(store_get("uiSoundVol", "10")); if (v > 40) store_set("uiSoundVol", "40"); else if (v % 5 || v < 5) { char b[8]; snprintf(b, sizeof b, "%d", v < 5 ? 5 : (v + 2) / 5 * 5); store_set("uiSoundVol", b); } }
  set_s(&audS[5], "uiSoundVol", "Interface sound level", "Of the TV\xe2\x80\x99s volume", UIVOL, 8, "10"); audS[5].sub = 1;
  set_s(&lookAcc, "accent", "Accent colour", "Dynamic: the colours of the title you open", ACCENT_OPTS, 20, look_def("accent"));
  set_s(&lookB[1], "clockFormat", "Clock", "24-hour or 12-hour time, everywhere the app shows it", CLOCKO, 2, look_def("clockFormat"));
  set_s(&lookB[2], "spoilers", "Spoilers", "", SPOILO, 3, look_def("spoilers"));
  set_s(&lookB[0], "ssDelay", "Screensaver", "After a while without a key, the titles of the moment fill the screen", SS_OPTS, 5, look_def("ssDelay"));
  set_s(&langOpt, "uiLang", "Language", "The app restarts in the new language", NULL, 0, "auto");
  { Setting *s = &langOpt; int n = 0; s->dyn[n].v = "auto"; s->dyn[n].lb = "Auto"; n++; s->dyn[n].v = "en"; s->dyn[n].lb = "English"; n++;
    static const char *ORDER[] = { "fr", "es", "de", "it", "pt", "pt-BR", "nl", "pl", "ro", "hu", "cs", "sk", "hr", "sr", "sv", "da", "no", "fi", "tr", "id", "vi", "ru", "uk", "bg", "el", "ar", "fa" };
    for (int j = 0; j < (int)(sizeof ORDER / sizeof *ORDER) && n < 40; j++) { int have = 0; for (int i = 0; i < i18n_lang_count(); i++) if (!strcmp(i18n_lang_code(i), ORDER[j])) have = 1; if (!have) continue;
      snprintf(s->dynS[n], 64, "%s", ORDER[j]); s->dyn[n].v = s->dynS[n]; s->dyn[n].lb = i18n_lang_name(ORDER[j]); n++; }
    s->opts = s->dyn; s->nopts = n; }
  int nl = lang_opts(), njf = jf_opts(), ndc = dc_opts();
  set_act(&acctS[0], "__logout", "Log out", ""); /* (who it is: the card above it) */
  int nab = about_opts();
  /* grouped by task: what you watch, what the screens look like, account and system; Log out on its own, last */
  Cat c[11] = {
    { "General", "Playback", "set_play", "Best stream, next episode", NULL, playS, 4, 0 },
    { "General", home_rows_only() ? "Arrange rows" : "Home Studio", "pf_edit", "", "hdemo", NULL, 0, 0, 2 },
    { "General", "Player Studio", "ps_picture", "", "pdemo", NULL, 0, 0, 1 },
    { "General", "Audio and subtitles", "set_aud", "Audio and subtitle languages, DTS, interface sounds", NULL, audS, 6, 0 },
    { "General", "Appearance", "set_look", "Accent colour, screensaver, clock, trailers", "look", lookS, 6, 0 },
    { "Account and system", "Language", "set_lang", "The language of the app", NULL, langS, nl, 0 },
    { "Account and system", "Profiles", "wn_people", "", NULL, profS, prof_opts(), 0 },
    { "Account and system", "Jellyfin", "set_addon", "Server, bitrate and library sync", NULL, jfS, njf, 0 },
    { "Account and system", "Discord RPC", "set_acct", "Show what you watch on Discord", NULL, dcS, ndc, 0 },
    { "Account and system", "About", "info", "Version, logs and stats", "about", supS, nab, 0 },
    { "", "Log out", "set_out", "", "acct", acctS, 0, 1 } };
  int fullHome = home_edit_available() && !home_rows_only();
  ncat = 0; for (int i = 0; i < 11; i++) if ((c[i].go != 2 || home_edit_available()) && (c[i].opts != lookS || !fullHome)) cats[ncat++] = c[i];
  play_layout(); S.dirty = 1;
  best_caps_probe(caps_known, NULL); /* (the Dolby Vision row, once the TV has said) */
}
static const char *cur_val(const Setting *o) { if (!strcmp(o->k, "__profAsk")) return profiles_ask_at_start() ? "true" : "false"; if (!strcmp(o->k, "__jfSyncPlay")) return syncplay_in_group() ? syncplay_group_id() : ""; return store_get(o->k, o->d); }
static int is_switch(const Setting *o) { return !o->action && !o->info && o->nopts == 2 && !strcmp(o->opts[0].v, "true") && !strcmp(o->opts[1].v, "false"); }
static int font_wt(const Setting *o, const char *v, int w) { if (!strcmp(o->k, "subsFont")) return text_sub_weight(w, atoi(v), 0); if (!strcmp(o->k, "subsFontAr")) return text_sub_weight(w, 0, atoi(v)); return w; } /* a font's own name drawn in it */
static const char *val_text(const Setting *o, char *buf, size_t cap) {
  if (o->off) return T("No drive");
  if (!strcmp(o->k, "__jfSyncPlay")) {
    if (syncplay_in_group()) {
      snprintf(buf, cap, "%s (%s)", syncplay_group_name()[0] ? syncplay_group_name() : "Group", syncplay_group_state());
      return buf;
    }
    SpGroup gs[16]; int ng = syncplay_groups(gs, 16);
    if (ng > 0) snprintf(buf, cap, "%d available", ng);
    else snprintf(buf, cap, "%s", T("Not connected"));
    return buf;
  }
  const char *cur = cur_val(o);
  if (o->multi) {
    int cnt = 0, shown = 0; size_t pos = 0; buf[0] = 0;
    for (int i = 0; i < o->nopts; i++) {
      if (!os_lang_has(cur, o->opts[i].v)) continue;
      cnt++;
      if (shown < 2) {
        pos += (size_t)snprintf(buf + pos, cap - pos, "%s%s", shown ? ", " : "", T(o->opts[i].lb));
        shown++;
      }
    }
    if (cnt > 2 && pos + 8 < cap) snprintf(buf + pos, cap - pos, " +%d", cnt - 2);
    return buf[0] ? buf : T("None");
  }
  if (!strcmp(o->k, "uiLang")) { if (!strcmp(cur, "auto")) { snprintf(buf, cap, "%s", T1("Auto ({lang})", "lang", i18n_lang_name(i18n_tv_lang()))); return buf; } return i18n_lang_name(cur); }
  for (int i = 0; i < o->nopts; i++) if (!strcmp(o->opts[i].v, cur)) { if (!strcmp(o->k, "subsFontAr")) { snprintf(buf, cap, "%s  \xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7", T(o->opts[i].lb)); return buf; } return T(o->opts[i].lb); } /* (an Arabic font: a sample beside its name) */
  return o->nopts ? T(o->opts[0].lb) : "";
}
/* a new category's settings come in from the side the focus moved to */
static void show_cat(int i, int dir) { S.shown = i; S.optsAt = app_now(); S.optsDir = dir; S.dirty = 1; S.raShown = -1; if (i >= 0 && i < ncat && cats[i].opts == jfS) syncplay_refresh_groups(); }
static struct { int on, cat, idx; } resumeAt; /* Edit Home opened from here: back on its row when it closes */
static void enter(const void *p) { (void)p;
  const char *email = sb_user_email();
  snprintf(S.acct, sizeof S.acct, "%s", email && *email ? email : T("Signed in"));
  lookList = 1; (void)openLookList; build(); S.zone = 0; S.cat = 0; S.idx = 0; S.pick = -1; show_cat(0, 1);
  tween_set(&S.catsY, 0); tween_set(&S.optsY, 0); tween_set(&S.pickY, 0); tween_set(&S.pkA, 0); tween_set(&S.pkX, 0); tween_set(&S.loA, 1);
  memset(&S.hc, 0, sizeof S.hc); memset(&S.ho, 0, sizeof S.ho); memset(&S.hp, 0, sizeof S.hp);
  S.enterAt = app_now(); S.keysAt = -10; S.keysZone = 0;
  if (resumeAt.on) { resumeAt.on = 0; S.cat = resumeAt.cat; show_cat(S.cat, 1); S.zone = cats[S.cat].go ? 0 : 1; S.idx = resumeAt.idx < cats[S.cat].n ? resumeAt.idx : 0; S.enterAt = app_now() - 10; }
  if (openLookList) { openLookList = 0; for (int i = 0; i < ncat; i++) if (cats[i].opts == lookS) { S.cat = i; show_cat(i, 1); S.zone = 1; S.idx = 0; } } /* (yellow on a Home with nothing to show: the plain list) */ /* (back from Edit Home: where it was opened, no entrance) */
}
static void logout_now(void) { toast(T("Signing out…"), 1500, NULL); sb_logout(); board_invalidate(); app_go(SCR_LOGIN, NULL, 1); }
/* Log out signs the whole account out: with main locked and another profile in use, main's code first (the lock pad) */
static void logout(void) { if (profiles_count() > 1 && !profiles_is_main() && profiles_locked(PROF_MAIN)) { fprintf(stderr, "[profiles] Log out: main's code asked first\n"); whos_lock_then(PROF_MAIN, logout_now); return; } logout_now(); }
static void on_jf_sync_done(int changed, void *ud) {
  (void)changed; (void)ud;
  board_invalidate();
  toast(T("Libraries refreshed"), 2200, NULL);
}
static void on_sync_lib(int changed, void *ud) { (void)ud; if (changed) board_invalidate(); }
/* the best stream: switched on only once the line is measured (once, kept); the row says why meanwhile */
static int ab_busy(const Setting *o) { return !strcmp(o->k, "autoBest") && best_speed_busy(); }
static void on_speed(int ok, double mbps, void *ud) { (void)mbps; (void)ud;
  if (!ok) { toast(T("Could not check the connection. Try again in a moment"), 2600, NULL); return; }
  store_set("autoBest", "true"); toast(T1("Your connection: {n} Mbps. Play now starts the best stream", "n", store_get("netMbps", "0")), 3800, NULL); }
int settings_apply_pref(const char *k, const char *v) {
  if (!strcmp(store_get(k, ""), v)) return 0;
  if (!strcmp(k, "autoBest") && !strcmp(v, "true") && !best_on()) { if (!best_speed_busy()) { best_caps_probe(NULL, NULL); best_speed_run(on_speed, NULL); } return 1; } /* (on only once this TV's line is measured, as here) */
  if (!strcmp(k, "uiLang")) { store_set("uiLang", v); i18n_init(plat_asset_dir(), v); text_set_rtl(i18n_rtl()); text_gc(); board_invalidate(); /* the whole app in the phone's language, at once */
    if (SCR == SCR_SET) { int c = S.cat, i = S.idx, z = S.zone; enter(NULL); S.cat = c; S.idx = i; S.zone = z == 2 ? 1 : z; show_cat(c, 0); S.enterAt = app_now() - 10; } return 1; }
  store_set(k, v); S.dirty = 1;
  if (!strcmp(k, "bingeWatch")) store_set("enableNextVideo", v);
  if (!strcmp(k, "bgTrailer") || !strcmp(k, "seekPreviews") || !strcmp(k, "uiSound")) play_layout();
  if (!strcmp(k, "playFromHome")) board_invalidate();
  if (!strcmp(k, "accent")) accent_apply();
  return 1;
}
static void ab_tick(void) {
  { static int prevRow; if (!prevRow && prev_available()) { prevRow = 1; play_layout(); S.dirty = 1; } } /* (its library was looked at in the background: the row comes in once that is known) */
  { const char *m = store_get("accent", "logo"), *d = !strcmp(m, "logo") ? "Dynamic: the colours of the logo of the title you open" : !strcmp(m, "adaptive") ? "Dynamic: the colours of the poster of the title you open" : "One colour everywhere in the app"; /* the accent row says what its choice does */
    if (strcmp(lookAcc.ds, d)) { snprintf(lookAcc.ds, sizeof lookAcc.ds, "%s", d); if (!strcmp(lookS[0].k, "accent")) lookS[0] = lookAcc; S.dirty = 1; } }
  best_tick();
  /* (the row's words are made here, translated, with the kept speed in them) */
  char d[192]; if (best_speed_busy()) snprintf(d, sizeof d, "%s", T("Testing your speed. Stay here a few seconds"));
  else if (best_on()) snprintf(d, sizeof d, "%s", T1("Set for {n} Mbps. New network? Switch off and on again", "n", store_get("netMbps", "0")));
  else snprintf(d, sizeof d, "%s", T("Play starts the best stream for this TV and your internet speed"));
  if (strcmp(playBase[4].ds, d)) { snprintf(playBase[4].ds, sizeof playBase[4].ds, "%s", d); playBase[4].raw = 0; play_layout(); S.dirty = 1; }
  { static unsigned lastSpVer; unsigned sv = syncplay_version();
    if (sv != lastSpVer) {
      lastSpVer = sv;
      for (int i = 0; i < ncat; i++) if (cats[i].opts == jfS) {
        for (int j = 0; j < cats[i].n; j++) if (!strcmp(jfS[j].k, "__jfSyncPlay")) {
          jf_sp_fill(&jfS[j]);
          if (S.zone == 2 && S.cat == i && S.idx == j && jfS[j].nopts > 0 && S.pick >= jfS[j].nopts) S.pick = jfS[j].nopts - 1;
        }
      }
      S.dirty = 1;
    } }
  { static unsigned lastDcVer; unsigned dv = discord_version();
    if (dv != lastDcVer) {
      lastDcVer = dv;
      set_count(dcS, dc_opts());
      S.dirty = 1;
    } }
}
static void set_val(Setting *o, const char *v, int dir) {
  if (!strcmp(o->k, "__profAsk")) { int on = !strcmp(v, "true"); if (on != profiles_ask_at_start()) { profiles_set_ask_at_start(on); sound_play(SND_TOGGLE); orbs_pulse(ORB_DONE, 0.45f); } return; } /* (kept in the account's list of profiles, not a setting) */
  if (strcmp(store_get(o->k, o->d ? o->d : ""), v)) { sound_play(SND_TOGGLE); orbs_pulse(ORB_DONE, is_switch(o) ? 0.45f : 0.3f); } /* a switch or a choice: its own tone, and the glows feel it */
  if (!strcmp(o->k, "autoBest") && !strcmp(v, "true") && !best_on()) { if (!best_speed_busy()) { best_caps_probe(NULL, NULL); best_speed_run(on_speed, NULL); } return; }
  if (!strcmp(o->k, "uiLang")) { if (strcmp(v, store_get("uiLang", "auto"))) { store_set("uiLang", v); i18n_init(plat_asset_dir(), v); text_set_rtl(i18n_rtl()); text_gc(); board_invalidate();
      int c = S.cat, i = S.idx, z = S.zone; enter(NULL); S.cat = c; S.idx = i; S.zone = z == 2 ? 1 : z; show_cat(c, 0); S.enterAt = app_now() - 10; } return; } /* the same place, in the new language */
  store_set(o->k, v); S.dirty = 1;
  if (!strcmp(o->k, "defaultAudioTrack")) store_set("enableDefaultAudioTrack", strcmp(v, "orig") ? "true" : "false"); /* (a language: picked by itself; Original: the film's own. Kept for the phone's remote and older builds) */
  if (!strcmp(o->k, "playFromHome")) board_invalidate(); /* (Home's buttons come and go with it) */
  if (!strcmp(o->k, "bgTrailer") || !strcmp(o->k, "seekPreviews") || !strcmp(o->k, "uiSound")) play_layout(); /* its volume row comes and goes with it, right under it */
  if (!strcmp(o->k, "bingeWatch")) store_set("enableNextVideo", v);
  if (!strcmp(o->k, "accent")) accent_apply();
  if (!strncmp(o->k, "discord", 7)) discord_config_changed();
  /* only the row changes: a value slides in from the side pressed */
  if (S.idx < MAXROWS && !is_switch(o)) { RowA *r = &S.ra[S.idx]; r->vAt = app_now(); r->vDir = dir; }
}

/* ---- layout ---- */
static float about_h(void);
#define PVR_W 178.0f                         /* the window: about the row's own height, 16:9 */
#define PVR_H 100.0f
#define PVR_R 14.0f                          /* its corners */
static int pv_kind(const Setting *o) { return !strcmp(o->k, "nextCard") ? 1 : !strcmp(o->k, "skipIntro") ? 2 : 0; }
/* Edit Home's row, at its far end: "Press {key} on Home", the remote's yellow key drawn where {key} stands (one line, the words as the language puts them) */
static void yh_parts(char *pre, char *post, size_t n) { const char *t = T("Press {key} on Home"), *k = strstr(t, "{key}"); if (!k) { snprintf(pre, n, "%s", t); post[0] = 0; return; }
  snprintf(pre, n, "%.*s", (int)(k - t), t); snprintf(post, n, "%s", k + 5); size_t l = strlen(pre); while (l && pre[l - 1] == ' ') pre[--l] = 0; const char *q = post; while (*q == ' ') q++; memmove(post, q, strlen(q) + 1); }
static float yh_w(void) { char a[96], b[96]; yh_parts(a, b, sizeof a); return (a[0] ? text_width(a, 24, 500, 0) + 10 : 0) + 42 + (b[0] ? 10 + text_width(b, 24, 500, 0) : 0); }
static void yh_draw(float R, float cy, uint32_t col, int rtl) { char a[96], b[96]; yh_parts(a, b, sizeof a); float w = yh_w(), x = rtl ? R + w : R - w, d = rtl ? -1 : 1; /* (right to left: the first words on the right) */
  if (a[0]) { float tw = text_width(a, 24, 500, 0); text_draw(a, rtl ? x - tw : x, cy - text_line_height(24) / 2.0f, 24, 500, col, 0, 0, ALIGN_LEFT); x += d * (tw + 10); }
  key_hint(rtl ? x - 42 : x, cy, K_YELLOW, "", col, 0); x += d * 42;
  if (b[0]) { x += d * 10; float tw = text_width(b, 24, 500, 0); text_draw(b, rtl ? x - tw : x, cy - text_line_height(24) / 2.0f, 24, 500, col, 0, 0, ALIGN_LEFT); } }
static float right_w(const Setting *o, int focused) { /* what sits right of the words: a switch, a value with its arrows */
  if (ab_busy(o)) return 24 + 300; /* the live speed and its ring */
  if (is_switch(o) && !o->action && !o->info) return 24 + 64;
  if (!strcmp(o->k, "__homeEdit") && !home_rows_only()) return 24 + yh_w(); /* Press [yellow] on Home, at its far end (not on a rows-only face: its remotes often have no colour keys) */
  if (o->action || o->info) return 0;
  char vb[128]; const char *vt = val_text(o, vb, sizeof vb);
  (void)focused; float dw = o->nopts >= 2 ? (o->nopts <= 7 ? (o->nopts - 1) * 11 + 16 : 96) : 0; /* (the dots under the value: as wide as they need) */
  return 24 + fmaxf(text_width(vt, 26, font_wt(o, cur_val(o), 600), 0), dw) + (pv_kind(o) ? PVR_W + 24 : 0); /* (a preview row: its window on the far side) */
}
#define DS_PX 26     /* a setting's description: 26 px on 34 px lines, at most 3 lines */
#define DS_LH 34.0f
/* the words under a row: only About's rows and the best stream's (its connection measured) keep them */
static int keep_ds(const Setting *o) { return (o >= supS && o < supS + sizeof supS / sizeof *supS) || (o >= jfS && o < jfS + sizeof jfS / sizeof *jfS) || (o >= dcS && o < dcS + sizeof dcS / sizeof *dcS) || !strcmp(o->k, "autoBest") || !strcmp(o->k, "__homeEdit") || !strcmp(o->k, "__pstudio"); }
static int ds_lines(const Setting *o) { if (!o->ds[0] || !keep_ds(o)) return 0; int n = text_wrap_count(o->raw ? o->ds : T(o->ds), CLW - 48 - right_w(o, 0), 3, DS_PX, 400, 0); return n < 1 ? 1 : n; }
static unsigned hash_s(const char *s, unsigned h) { while (*s) h = h * 31 + (unsigned char)*s++; return h; }
/* what a row draws beside its words, measured once: again when the layout is redone, its value or the language
   changes (a value set from elsewhere is caught by the comparison) */
typedef struct { const Setting *o; unsigned lay, lg; int busy, nl; char v[256], vt[128]; float rw[2], aw, bw, vw; } RowC;
static RowC rowC[MAXROWS]; static unsigned layVer;
static const RowC *row_c(const Setting *o, int i) {
  RowC *c = &rowC[i]; const char *cur = cur_val(o); int busy = ab_busy(o);
  if (c->o == o && c->lay == layVer && c->lg == i18n_gen() && c->busy == busy && !strcmp(c->v, cur ? cur : "")) return c;
  c->o = o; c->lay = layVer; c->lg = i18n_gen(); c->busy = busy; snprintf(c->v, sizeof c->v, "%s", cur ? cur : "");
  c->rw[0] = right_w(o, 0); c->rw[1] = right_w(o, 1); c->nl = ds_lines(o);
  char vb[128]; snprintf(c->vt, sizeof c->vt, "%s", val_text(o, vb, sizeof vb));
  c->aw = text_width(" \xe2\x80\xba", 26, 600, 0); c->bw = text_width("\xe2\x80\xb9 ", 26, 600, 0); c->vw = text_width(c->vt, 26, font_wt(o, cur_val(o), 600), 0);
  return c;
}
/* ---- a setting's own preview: a small screen on the right of its row ----
   Next episode card and Skip intro and recap each show, on the right of their row, the player as that setting makes it
   look, drawn by the player's own code at the screen's scale (ui/prompts.c). The rows keep their height whatever has
   the focus: moving between them moves nothing. The focused row's screen plays its scene; the others hold a still of
   it, a little dimmer. The value (Large, Auto...) sits left of the screen and changes the scene at once */
static double pvFocusAt, pvKindFocusAt[3]; static int pvFocusRow = -1; /* the focused preview row, since when; each scene's own start (kept while it fades back to its still) */
static void layout(void) {
  S.dirty = 0; layVer++;
  /* the categories: a group's name (22 px on 28, 30 above, 10 below), rows of 64 with 4 between; Log out under a line */
  float y = 0; const char *g = NULL; int k = 2; /* child 1 is the highlight: the entrance delays count from there */
  for (int i = 0; i < ncat; i++) { S.grpY[i] = -1; S.gap[i] = 0;
    if (!g || strcmp(cats[i].g, g)) { if (g) y += cats[i].g[0] ? 30 - ROWGAP : 22 - ROWGAP; g = cats[i].g;
      if (g[0]) { S.grpY[i] = y; S.grpK[i] = k++; y += 28 + 10; } else { S.gap[i] = 1; S.grpY[i] = y; S.grpK[i] = k++; y += 1 + 18; } }
    S.catY[i] = y; S.catK[i] = k++; y += 64 + ROWGAP; }
  S.catsH = y - ROWGAP;
  /* the shown category's settings: the heading, a preview, then the rows (68 at least, 16 above and below the words) */
  const Cat *c = &cats[S.shown]; S.prevH = !c->prev ? 0 : !strcmp(c->prev, "pdemo") || !strcmp(c->prev, "hdemo") ? CLW * 9 / 16 + 14 : !strcmp(c->prev, "about") ? about_h() + 14 : !strcmp(c->prev, "look") ? LOOK_H + 6 : !strcmp(c->prev, "acct") ? ACCT_H + 14 : 210 + 14; /* (the colour's picture sits right on its row) */
  y = HEADH + 18 + S.prevH; S.optN = c->n < MAXROWS ? c->n : MAXROWS;
  int same = S.raShown == S.shown;
  static RowA old[MAXROWS]; static float oldY[MAXROWS]; int oldN = S.optN0; memcpy(old, S.ra, sizeof old); memcpy(oldY, S.optY, sizeof oldY);
  for (int i = 0; i < S.optN; i++) { const Setting *o = &c->opts[i]; int nl = ds_lines(o); float h = 16 + 34 + (nl ? 4 + nl * DS_LH : 0) + 16; if (h < 68) h = 68;
    if (pv_kind(o) && h < PVR_H + 16) h = PVR_H + 16; /* (a preview row: room for its window, a little more than a row at most) */
    if (o->danger) y += 19; /* (under a line, as Log out) */
    if (is_pcard(o)) { h = PC_H; S.optY[i] = y; S.optH[i] = h; int last = i + 1 >= S.optN || !is_pcard(&c->opts[i + 1]); if (i % PC_COLS == PC_COLS - 1 || last) y += h + (last ? 22 : PC_GAP); } /* (a card: the row's place moves on after every 4th) */
    else { S.optY[i] = y; S.optH[i] = h; y += h + ROWGAP; }
    RowA *r = &S.ra[i]; unsigned hs = hash_s(o->ds, hash_s(o->lb, 7)), kh = hash_s(o->k, 3); int on = is_switch(o) && !strcmp(cur_val(o), "true");
    if (!same) { memset(r, 0, sizeof *r); tween_set(&r->swK, on); tween_set(&r->swC, on); r->vAt = r->txAt = -10; }
    else { int j = -1; for (int q = 0; q < oldN && q < MAXROWS; q++) if (old[q].kh == kh) { j = q; break; } /* the same row, maybe moved */
      if (j >= 0) { *r = old[j]; if (j != i || oldY[j] != S.optY[i]) { tween_set(&r->dy, oldY[j] + old[j].dy.v - S.optY[i]); tween_to(&r->dy, 0, 0.28f, GLIDE_EASE); } } /* it glides to its new place */
      else { memset(r, 0, sizeof *r); tween_set(&r->swK, on); tween_set(&r->swC, on); r->vAt = -10; r->txAt = app_now(); tween_set(&r->dy, -14); tween_to(&r->dy, 0, 0.28f, GLIDE_EASE); } /* a new row: in from just above, its words fading in */
      if (r->hash != hs && j >= 0) r->txAt = app_now(); tween_to(&r->swK, on, 0.26f, EASE_SNAP); tween_to(&r->swC, on, 0.22f, EASE_CSS_EASE); } /* changed words fade in, a knob glides */
    r->hash = hs; r->kh = kh; }
  S.optN0 = S.optN;
  S.optTot = y - ROWGAP + 28; S.raShown = S.shown;
}

/* ---- the highlight ---- */
#define SUBIN 52.0f /* a sub-setting: set in under the one it belongs to */
static float hlIn; /* the inset of the row the highlight goes to (set before hl_to) */
static uint32_t hl_col(const Hl *p) { return p->ct.on ? col_mix(p->from, p->to, ease_apply(EASE_CSS_EASE, timer_x(&p->ct))) : p->to; }
static void hl_to(Hl *p, float y, float h, int on, uint32_t col) {
  int snap = on && !p->on; p->on = on; /* it appears in place, and glides from then on */
  tween_to(&p->a, on ? 1 : 0, 0.16f, EASE_CSS_EASE);
  if (on) { if (snap) { tween_set(&p->y, y); tween_set(&p->h, h); tween_set(&p->in, hlIn); } else { tween_to(&p->y, y, 0.24f, EASE_SNAP); tween_to(&p->h, h, 0.24f, EASE_SNAP); tween_to(&p->in, hlIn, 0.24f, EASE_SNAP); } }
  if (col != p->to) { p->from = snap || p->a.v <= 0.001f ? col : hl_col(p); p->to = col; if (p->from != col) timer_start(&p->ct, 0.2f); }
}
static void hl_tick(Hl *p, float dt) { tween_tick(&p->in, dt); tween_tick(&p->y, dt); tween_tick(&p->h, dt); tween_tick(&p->a, dt); timer_tick(&p->ct, dt); timer_tick(&p->pr, dt); }
static void hl_press(Hl *p) { timer_start(&p->pr, 0.25f); } /* OK: the highlight gives under the press */
static void hl_draw(const Hl *p, float x, float w, float oy) {
  if (p->a.v <= 0.001f) return;
  float s = 1; if (p->pr.on) { float t = p->pr.t; s = t < 0.09f ? 1 - 0.03f * ease_apply(EASE_SNAP, t / 0.09f) : 0.97f + 0.03f * ease_apply(EASE_SNAP, (t - 0.09f) / 0.16f); }
  float y = oy + p->y.v, h = p->h.v; if (s != 1) gfx_scale_push(s, s, x + w / 2, y + h / 2);
  uint32_t c = hl_col(p); if ((c >> 24) > 160) lglass_tint(x, y, w, h, 16, c, p->a.v); /* the lit one: glass, corner to corner, a thin glassy edge */
  else { gfx_rrect(x, y, w, h, 16, col_alpha(c, p->a.v)); gfx_ring(x, y, w, h, 16, 1, WHITE_A((int)(38 * p->a.v))); } /* (the section you are in: a faint glass mark) */
  if (s != 1) gfx_scale_pop();
}

/* ---- the drill-in choice list ---- */
static void os_lang_toggle(const Setting *o, const char *code) {
  const char *cur = cur_val(o);
  int cnt = 0;
  for (int i = 0; i < o->nopts; i++) if (os_lang_has(cur, o->opts[i].v)) cnt++;
  int had = os_lang_has(cur, code);
  if (had && cnt <= 1) { nudge_start(&S.nudge, K_RIGHT); return; }
  char out[256] = ""; size_t pos = 0;
  for (int i = 0; i < o->nopts; i++) {
    int on = !strcmp(o->opts[i].v, code) ? !had : os_lang_has(cur, o->opts[i].v);
    if (on) pos += (size_t)snprintf(out + pos, sizeof out - pos, "%s%s", pos ? "," : "", o->opts[i].v);
  }
  store_set(o->k, out);
  S.dirty = 1;
  sound_play(SND_TOGGLE);
}
static void open_pick(void) {
  Setting *o = &cats[S.cat].opts[S.idx];
  if (!strcmp(o->k, "__jfSyncPlay")) { jf_sp_fill(o); syncplay_refresh_groups(); }
  const char *cur = cur_val(o); S.pick = 0; if (!o->multi) for (int j = 0; j < o->nopts; j++) if (!strcmp(o->opts[j].v, cur)) S.pick = j;
  S.zone = 2; tween_to(&S.pkA, 1, 0.22f, EASE_CSS_EASE); tween_to(&S.pkX, 1, 0.26f, EASE_SNAP); tween_set(&S.pickY, 0); S.pickAt = app_now(); memset(&S.hp, 0, sizeof S.hp);
}
static void close_pick(void) { S.zone = 1; S.pick = -1; tween_to(&S.pkA, 0, 0.22f, EASE_CSS_EASE); tween_to(&S.pkX, 0, 0.26f, EASE_SNAP); }
/* a tab that is the button: Player Studio opens over Settings; Home Studio on Home itself (Back: here again) */
static void go_open(int go) { if (go == 1) pstudio_open(PSTUDIO_SUBS); else { resumeAt.on = 1; resumeAt.cat = S.cat; resumeAt.idx = 0; homeedit_open_home(); } }
static void go_hit(int i, int b) { (void)i; (void)b; int w = topNav.active; topNav.active = 0; if (S.cat != S.shown) { S.cat = S.shown; } if (w || S.zone != 0) S.zone = 0; } /* (the picture: its tab focused, a click opens it) */
static void go_preview(const Cat *c, float x, float y, float w, float h) {
  int ok = c->go == 1 ? pstudio_demo_draw(x, y, w, h, 18, 1) : homeedit_demo_draw(x, y, w, h, 18, 1);
  if (!ok) { gfx_rrect(x, y, w, h, 18, RGBA(28, 26, 36, 255)); icon_draw(c->ic, x + w / 2 - 36, y + h / 2 - 36, 72, WHITE_A(120)); } /* (open, or no offscreen pictures: its sign) */
  gfx_ring(x, y, w, h, 18, 1.5f, WHITE_A(36)); if (S.zone != 2) hit_add(x, y, w, h, go_hit, NULL, 0, 0); }
static int key(int k) {
  if (k == K_OK) hl_press(S.zone == 0 ? &S.hc : S.zone == 2 ? &S.hp : &S.ho);
  if (S.zone == 2) { Setting *o = &cats[S.cat].opts[S.idx];
    if (k == K_UP) { if (S.pick > 0) S.pick--; else nudge_start(&S.nudge, k); }
    else if (k == K_DOWN) { if (S.pick < o->nopts - 1) S.pick++; else nudge_start(&S.nudge, k); }
    else if (k == K_RIGHT) nudge_start(&S.nudge, k);
    else if (k == K_OK) {
      if (!strcmp(o->k, "__jfSyncPlay")) {
        const char *v = o->opts[S.pick].v;
        if (!strcmp(v, "__sp_refresh")) { syncplay_refresh_groups(); toast(T("Refreshing SyncPlay…"), 1200, NULL); return 1; }
        close_pick();
        if (!strcmp(v, "__sp_create")) syncplay_create(NULL, NULL, 0);
        else if (!strcmp(v, "__sp_leave")) syncplay_leave();
        else syncplay_join(v);
        return 1;
      }
      if (o->multi) { os_lang_toggle(o, o->opts[S.pick].v); return 1; }
      const char *v = o->opts[S.pick].v; close_pick(); set_val(o, v, 0); return 1;
    }
    else if (k == K_LEFT || k == K_BACK) { close_pick(); return 1; }
    return 1; }
  if (S.zone == 0) { int c = S.cat;
    int toPage = k == (app_rtl() ? K_LEFT : K_RIGHT);
    if (cats[c].go && (k == K_OK || toPage)) { if (k == K_OK) go_open(cats[c].go); else nudge_start(&S.nudge, k); return 1; } /* (the tab itself opens it: one press) */
    else if (cats[c].out && (k == K_OK || toPage)) { if (k == K_OK) logout(); else nudge_start(&S.nudge, k); return 1; } /* Log out: OK signs out, nothing to open */
    if (k == K_DOWN) { if (c < ncat - 1) S.cat++; else nudge_start(&S.nudge, k); }
    else if (k == K_LEFT) nudge_start(&S.nudge, k);
    else if (k == K_UP) { if (c > 0) S.cat--; else { topnav_focus(); return 1; } }
    else if (k == K_RIGHT || k == K_OK) { S.zone = 1; S.idx = 0; }
    else if (k == K_BACK) return 0;
    if (S.cat != c) { S.idx = 0; show_cat(S.cat, S.cat > c ? 1 : -1); } /* (on Log out: who is signed in, its card) */
    return 1; }
  if (cats[S.cat].go) { if (k == K_OK) go_open(cats[S.cat].go); else if (k == K_BACK || k == (app_rtl() ? K_RIGHT : K_LEFT)) S.zone = 0; else nudge_start(&S.nudge, k); return 1; } /* (its page has no rows: OK opens it, from wherever the focus is) */
  Cat *cat = &cats[S.cat]; Setting *op = S.idx < cat->n ? &cat->opts[S.idx] : NULL;
  if (best_speed_busy()) { if (k == K_BACK) { best_speed_cancel(); toast(T("Speed test stopped"), 1800, NULL); } else nudge_start(&S.nudge, k); return 1; } /* the test: held on its row, in view, till it lands; Back stops it */
  if (wnBtn) { if (cat->opts != supS) wnBtn = 0;
    else { if (k == K_OK) welcome_show_whatsnew(); else if (k == K_DOWN) wnBtn = 0; else if (k == K_LEFT || k == K_BACK) { wnBtn = 0; S.zone = 0; } else nudge_start(&S.nudge, k); return 1; } }
  if (k == K_UP && S.idx == 0 && cat->opts == supS) { wnBtn = 1; return 1; } /* up from About's first row: What's new */
  if (op && op->off && (k == K_OK || k == K_RIGHT)) { nudge_start(&S.nudge, k); return 1; } /* a greyed row: read, not changed */
  if (cat->opts == profS && (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN)) { /* the cards: a grid */
    int nc = 0; while (nc < cat->n && is_pcard(&cat->opts[nc])) nc++; int i = S.idx;
    if (i < nc) { int col = i % PC_COLS;
      if (k == K_LEFT) { if (col > 0) S.idx--; else S.zone = 0; }
      else if (k == K_RIGHT) { if (col < PC_COLS - 1 && i + 1 < nc) S.idx++; else nudge_start(&S.nudge, k); }
      else if (k == K_UP) { if (i >= PC_COLS) S.idx -= PC_COLS; else nudge_start(&S.nudge, k); }
      else { if (i + PC_COLS < nc) S.idx += PC_COLS; else if ((i / PC_COLS) < (nc - 1) / PC_COLS) S.idx = nc - 1; else if (nc < cat->n) S.idx = nc; else nudge_start(&S.nudge, k); } /* (down: the card under it, the last card, then Ask at start) */
      return 1; }
    if (k == K_UP && i == nc && nc > 0) { S.idx = ((nc - 1) / PC_COLS) * PC_COLS; return 1; } } /* (up from Ask at start: the last row's first card) */
  if (op && op->off && k == K_LEFT) { S.zone = 0; return 1; } /* (and Left goes back to the list: it has no values to flick through) */
  if (k == K_DOWN) { int j = S.idx + 1; if (j < cat->n) S.idx = j; else nudge_start(&S.nudge, k); } /* greyed rows can be reached (and read), they just do nothing */
  else if (k == K_UP) { int j = S.idx - 1; if (j >= 0) S.idx = j; else nudge_start(&S.nudge, k); }
  else if (0 && k == K_BACK && lookList && cat->opts == lookS && home_edit_available()) { lookList = 0; play_layout(); S.idx = 1; S.dirty = 1; return 1; } /* (the list: Back to its row) */
  else if (k == K_BACK) { S.zone = 0; return 1; }
  else if ((k == K_LEFT || k == K_RIGHT) && op && op->info) { if (k == K_LEFT) S.zone = 0; else nudge_start(&S.nudge, k); }
  else if (k == K_RIGHT && op && op->action) nudge_start(&S.nudge, k);
  else if ((k == K_LEFT || k == K_RIGHT) && op && !op->action && op->nopts > 0) { /* flick through the values: applied at once */
    if (op->multi || !strcmp(op->k, "__jfSyncPlay")) { if (k == K_LEFT) S.zone = 0; else open_pick(); return 1; }
    if (!strcmp(op->k, "uiLang")) { open_pick(); return 1; } /* a new language restarts the app: choose it in the list */
    if (is_switch(op)) { set_val(op, k == K_RIGHT ? "true" : "false", 0); return 1; }
    const char *cur = cur_val(op); int ci = 0; for (int i = 0; i < op->nopts; i++) if (!strcmp(op->opts[i].v, cur)) ci = i;
    ci = (ci + (k == K_RIGHT ? 1 : -1) + op->nopts) % op->nopts; set_val(op, op->opts[ci].v, app_mirror_key(k) == K_RIGHT ? 1 : -1); return 1; }
  else if (k == K_LEFT) S.zone = 0;
  else if (k == K_OK && op) {
    if (op->info) return 1;
    if (op->action && !strncmp(op->k, "__lang:", 7)) { set_val(&langOpt, op->k + 7, 0); return 1; } /* a language: at once */
    if (op->action) {
      if (!strncmp(op->k, "__prof:", 7)) { int i = (int)(op - cat->opts); if (i >= 0 && i < PROF_MAX + 2 && pcFd[i] > 0) whos_edit_from(op->k + 7, pcFx[i], pcFy[i], pcFd[i]); else whos_edit(op->k + 7); return 1; }
      if (!strcmp(op->k, "__profAdd")) { whos_edit(NULL); return 1; }
      if (!strcmp(op->k, "__lookList")) { lookList = 1; play_layout(); S.idx = 0; S.dirty = 1; return 1; } /* the plain list, in place (Back: the two rows again) */
      if (!strcmp(op->k, "__pstudio")) { pstudio_open(PSTUDIO_SUBS); return 1; } /* over Settings, on this page's stop; closing: this row again */
      if (!strcmp(op->k, "__homeEdit")) { resumeAt.on = 1; resumeAt.cat = S.cat; resumeAt.idx = S.idx; homeedit_open_home(); return 1; }
      if (!strcmp(op->k, "__jfSync")) { toast(T("Syncing…"), 1500, NULL); sb_sync_addons(on_jf_sync_done, NULL); sb_pull_library(on_sync_lib, NULL); return 1; }
      if (!strcmp(op->k, "__dcAuth")) { qrcard_show_discord(on_dc_qr_done, NULL); return 1; }
      if (!strcmp(op->k, "__dcTest")) {
        if (!discord_signed_in()) toast(T("Sign in to Discord first"), 2200, NULL);
        else { discord_send_test(); toast(T("Sending test presence for 30s…"), 2600, NULL); }
        return 1;
      }
      if (!strcmp(op->k, "__dcSignOut")) { discord_sign_out(); play_layout(); S.dirty = 1; toast(T("Signed out of Discord"), 2200, NULL); return 1; }
      if (!strcmp(op->k, "__logs")) logcard_show(); else if (!strcmp(op->k, "__guide")) welcome_show_guide();
      else if (!strcmp(op->k, "__logout")) logout(); return 1; } /* (only Log out signs out: a row with no action of its own does nothing) */
    if (is_switch(op)) { set_val(op, !strcmp(cur_val(op), "true") ? "false" : "true", 0); return 1; } /* a switch: OK flips it */
    open_pick(); return 1; }
  return 1;
}
static Tween catFk[32], catCk[32]; /* a category: focused / the one shown while the rows have the focus (eased) */
static Tween pnH; /* the panel's height */
#define GO_PNH ((CLY - WY) + HEADH + 18 + CLW * 9 / 16 + 30) /* (the picture, and as much under it as beside it) */
static void tick(float dt) {
  { float want = ncat && cats[S.shown].go ? GO_PNH : fminf(COLH, (CLY - WY) + S.optTot); if (want < 200) want = 200;
    if (S.zone == 2 && S.cat < ncat && S.idx < cats[S.cat].n && cats[S.cat].opts) want = fminf(COLH, (PKY - WY) + cats[S.cat].opts[S.idx].nopts * 72.0f - 4 + 30); /* (choices open over it: the panel as tall as they are) */ /* (every page: the panel as tall as what it holds, the column's height at most: a longer page scrolls in it) */ tween_set(&pnH, want); (void)dt; } /* (at once: the panel is the page's size the moment it shows, never growing or shrinking in view) */
  { extern int welcome_covers(void); int g = ncat ? cats[S.shown].go : 0; if (!welcome_covers()) { if (g != 1) pstudio_demo_free(); if (g != 2) homeedit_demo_free(); } } /* (a big picture only while its page shows; the guide over Settings may be drawing them) */
  ab_tick();
  { static unsigned ph; static char pa[12]; if (profiles_list_hash() != ph || strcmp(pa, profiles_active())) { ph = profiles_list_hash(); snprintf(pa, sizeof pa, "%s", profiles_active()); set_count(profS, prof_opts()); S.dirty = 1; } } /* a profile made, renamed or gone */
  if (update_serial() != aboutSeen) { for (int i = 0; i < ncat; i++) if (cats[i].opts == supS) { cats[i].n = about_opts(); if (S.cat == i && S.idx >= cats[i].n) S.idx = cats[i].n - 1; } S.dirty = 1; } /* the update moved on: its rows follow */
  { int fr = (S.zone == 1 || S.zone == 2) && S.cat == S.shown && S.idx < cats[S.shown].n && S.idx < MAXROWS && pv_kind(&cats[S.shown].opts[S.idx]) ? S.idx : -1; if (fr != pvFocusRow) { pvFocusRow = fr; pvFocusAt = app_now(); if (fr >= 0) pvKindFocusAt[pv_kind(&cats[S.shown].opts[fr])] = pvFocusAt; } } /* (a preview row focused: its scene plays from here) */
  if (S.dirty) layout();
  nudge_tick(&S.nudge, dt); tween_tick(&S.catsY, dt); tween_tick(&S.optsY, dt); tween_tick(&S.pickY, dt); tween_tick(&S.pkA, dt); tween_tick(&S.pkX, dt); tween_tick(&S.loA, dt);
  hl_tick(&S.hc, dt); hl_tick(&S.ho, dt); hl_tick(&S.hp, dt);
  { int inZ = S.zone == 1 && S.cat == S.shown; for (int i = 0; i < S.optN; i++) { tween_tick(&S.ra[i].swK, dt); tween_tick(&S.ra[i].swC, dt); tween_tick(&S.ra[i].dy, dt); tween_to(&S.ra[i].fk, inZ && i == S.idx ? 1 : 0, 0.18f, EASE_CSS_EASE); tween_tick(&S.ra[i].fk, dt); } }
  for (int i = 0; i < ncat && i < 32; i++) { tween_to(&catFk[i], S.zone == 0 && i == S.cat ? 1 : 0, 0.18f, EASE_CSS_EASE); tween_to(&catCk[i], S.zone != 0 && i == S.cat ? 1 : 0, 0.18f, EASE_CSS_EASE); tween_tick(&catFk[i], dt); tween_tick(&catCk[i], dt); } /* (the categories' colours too) */
  { int kz = S.zone + (best_speed_busy() ? 10 : 0); if (kz != S.keysZone) { S.keysZone = kz; S.keysAt = app_now(); } } /* each new set of key hints fades in */
  /* the categories scroll only as far as the focus needs; the panel keeps the focused row clear of its bottom edge */
  float cb = S.catY[S.cat] + 64, cy = cb > COLH - 60 ? cb - COLH + 60 : 0; tween_to(&S.catsY, -cy, 0.22f, EASE_CSS_EASE);
  hl_to(&S.hc, S.catY[S.cat], 64, 1, S.zone == 0 ? (cats[S.cat].out ? RGB(0xc7, 0x5a, 0x5a) : ACC) : WHITE_A(24)); /* the section you are in: a light glass mark, not a dark one */
  tween_to(&S.loA, 1, 0.22f, EASE_CSS_EASE); /* (Log out shows who is signed in, at full strength) */
  int oz = S.zone != 0 && S.cat == S.shown && S.idx < S.optN; float oy = 0;
  if (oz) { float b = S.optY[S.idx] + S.optH[S.idx]; if (b > CLH - 72) { oy = b - CLH + 72; float mx = S.optTot - CLH; if (mx < 0) mx = 0; if (oy > mx) oy = mx; } }
  tween_to(&S.optsY, -oy, 0.22f, EASE_CSS_EASE);
  if (S.zone != 1) wnBtn = 0;
  hlIn = oz && S.idx < cats[S.cat].n && cats[S.cat].opts[S.idx].sub ? SUBIN : 0; hl_to(&S.ho, oz ? S.optY[S.idx] : 0, oz ? S.optH[S.idx] : 68, oz && !wnBtn && !(S.idx < cats[S.cat].n && is_pcard(&cats[S.cat].opts[S.idx])), oz && S.idx < cats[S.cat].n && cats[S.cat].opts[S.idx].off ? WHITE_A(34) : oz && S.idx < cats[S.cat].n && cats[S.cat].opts[S.idx].danger ? RGB(0xc7, 0x5a, 0x5a) : ACC); /* a greyed row: a quiet glass highlight, not the accent */
  if (S.zone == 2) { const Setting *o = &cats[S.cat].opts[S.idx]; float pb = S.pick * 72.0f + 68, pt = o->nopts * 72.0f - ROWGAP + 28, py = 0;
    if (pb > PKH - 72) { py = pb - PKH + 72; float mx = pt - PKH; if (mx < 0) mx = 0; if (py > mx) py = mx; }
    tween_to(&S.pickY, -py, 0.22f, EASE_SNAP); hl_to(&S.hp, S.pick * 72.0f, 68, 1, ACC); }
}
/* ---- drawing ---- */
static float stag(int k) { return k <= 2 ? 0 : k <= 7 ? (k - 2) * 0.03f : k <= 10 ? 0.18f : 0.21f; } /* the entrance stagger by child */
static float since(double at) { return (float)(app_now() - at); }
static float MX(float x, float w) { return app_rtl() ? SB_W - x - w : x; }  /* mirrored for right-to-left */
/* previews are drawn scenes: the subtitle line as it will look over a film-like dusk; the accent on a small mock of
   the player and its controls */
/* the previews: a title from Home behind them (its backdrop, framed as the app frames pictures), so they read as the
   app itself */
/* the previews' picture: the same film everywhere (every TV, every build, every run), a title from Home if it cannot load */
/* the app's own demo pictures (assets/guide), for the pictures of its screens */
static const char *demo_art(const char *file) { static char b[4][640]; static int k; k = (k + 1) & 3; snprintf(b[k], sizeof b[k], "file://%s/guide/%s", plat_asset_dir(), file); return b[k]; }
#define PREV_BG demo_art("demo1.bg.webp")
static GLuint prev_backdrop(float w, float h, float *u0, float *v0, float *u1, float *v1) {
  float asp = 0; GLuint t = img_get(PREV_BG, 1280, 720, &asp);
  if (!t && img_failed(PREV_BG)) { static Item it; static int have = -1; static double triedAt;
    if (have <= 0 && app_now() - triedAt > 2) { char rn[8]; triedAt = app_now(); have = board_sample(&it, 1, rn, 0) > 0; }
    char b[512]; if (have > 0 && sb_bg_mid(&it, b, sizeof b)[0]) t = img_get(b, 1280, 720, &asp); }
  if (!t || asp <= 0) return 0; img_cover_uv(asp, w / h, 0, u0, v0, u1, v1); return t;
}
/* the preview's picture, lightly blurred, for its glass (as the bar's: made again only when the picture changes) */
static GfxTarget pvT[3]; static GLuint pvSrc; static float pvW, pvH;
static GLuint prev_glass(float w, float h) {
  float u0, v0, u1, v1; GLuint bt = prev_backdrop(w, h, &u0, &v0, &u1, &v1); if (!bt) return 0;
  if (bt == pvSrc && pvW == w && pvH == h && pvT[1].fbo) return pvT[1].tex;
  int W = 480, H = (int)(480 * h / w), bw = W / 2, bh = H / 2; if (H < 8) return 0;
  for (int i = 0; i < 3; i++) { int tw = i ? bw : W, th = i ? bh : H; if (pvT[i].fbo && (pvT[i].w != tw || pvT[i].h != th)) gfx_target_free(&pvT[i]); if (!pvT[i].fbo && !gfx_target_create(&pvT[i], tw, th)) return 0; }
  float LH = SB_W * h / w;
  gfx_target_begin(&pvT[0], PAGE); gfx_image(bt, 0, 0, SB_W, LH, 0, WHITE_A(255), u0, v0, u1, v1); gfx_target_end();
  gfx_target_begin(&pvT[1], PAGE); gfx_image(pvT[0].tex, 0, 0, SB_W, LH, 0, WHITE_A(255), 0, 1, 1, 0); gfx_target_end();
  gfx_blur_pass(&pvT[2], pvT[1].tex, bw, bh, 0, 1.0f); gfx_blur_pass(&pvT[1], pvT[2].tex, bw, bh, 1, 1.0f);
  pvSrc = bt; pvW = w; pvH = h; return pvT[1].tex;
}
/* liquid glass over the preview's picture: its part under a box (x0, y0, w0, h0 the preview) */
static void prev_liquid(GLuint t, float x0, float y0, float w0, float h0, float x, float y, float w, float h, float pull, float lag) {
  if (!t) return; float u0 = (x - x0) / w0 + lag, u1 = (x + w - x0) / w0 + lag, v0 = 1 - (y - y0) / h0, v1 = 1 - (y + h - y0) / h0; gfx_liquid(t, x, y, w, h, h / 2, pull, 1, u0, v0, u1, v1); }
static void prev_frame(float x, float y, float w, float h, float dim) { /* the picture, or the page's own dark when it has none */
  float u0, v0, u1, v1; GLuint t = prev_backdrop(w, h, &u0, &v0, &u1, &v1);
  if (t) gfx_image(t, x, y, w, h, 18, WHITE_A(255), u0, v0, u1, v1); else gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
  if (dim > 0) gfx_rrect(x, y, w, h, 18, col_alpha(PAGE, dim));
}
/* ---- the settings' own previews (Next episode card, Skip intro and recap): the player, small ---- */
static float pv_ease(double t) { if (t <= 0) return 0; if (t >= 1) return 1; return (float)(0.5 - 0.5 * cos(t * 3.14159265358979)); }
/* the corner of the player where the thing comes (bottom right): a demo picture's matching part, framed in the window */
static void pv_corner(const char *file, float x, float y, float w, float h, float a) {
  float asp = 0; GLuint t = img_get(demo_art(file), 1280, 720, &asp);
  if (!t || asp <= 0) { gfx_rrect(x, y, w, h, PVR_R, col_alpha(RGB(0x1c, 0x1a, 0x24), a)); return; }
  float u0, v0, u1, v1; img_cover_uv(asp, 16.0f / 9, 0, &u0, &v0, &u1, &v1); /* the whole frame as the player shows it, then its lower right 40 % */
  float fu = 0.58f, fv = 0.58f; gfx_image(t, x, y, w, h, PVR_R, WHITE_A((int)(255 * a)), u0 + (u1 - u0) * fu, v0 + (v1 - v0) * fv, u1, v1); }
static void pv_frame_edge(float x, float y, float w, float h) { gfx_rrect_v(x, y + h * 0.45f, w, h * 0.55f, PVR_R, BLACK_A(0), BLACK_A(110)); gfx_ring(x, y, w, h, PVR_R, 1, WHITE_A(46)); } /* the lower part a touch darker, as under the player's prompts; a hairline edge */
/* the card's size: its own glide from one to the other when the value changes */
static float pv_compact(void) {
  static float from, to = -1; static double at; float want = !strcmp(store_get("nextCard", "large"), "compact");
  float e = pv_ease((app_now() - at) / 0.42), cur = to < 0 ? want : from + (to - from) * e;
  if (to < 0) { from = to = want; at = -10; } else if (want != to) { from = cur; to = want; at = app_now(); e = 0; cur = from; }
  return cur; }
/* Next episode card: the credits' corner, darker, with the card as the player draws it (small); Large / Compact glide
   into each other; counting down when the next episode starts by itself */
static void pv_next(float x, float y, float w, float h, double t) {
  float s = 0.16f; gfx_clip_push(x, y, w, h);
  pv_corner("demo1.bg.webp", x, y, w, h, 1); gfx_rrect(x, y, w, h, PVR_R, BLACK_A(118)); pv_frame_edge(x, y, w, h);
  NextCardSpec nc = { T("Next episode"), T("Next episode"), "S1 E2", "Paper Moons", "Two rival illustrators share one small studio for a summer, and one very large deadline.", demo_art("demo2.bg.webp"), pv_compact(), -1, 0 };
  int autoNext = strcmp(store_get("bingeWatch", "true"), "false") && strcmp(store_get("enableNextVideo", "true"), "false");
  double ct = fmod(t, 13.0); if (autoNext) { nc.autoK = pv_ease((ct - 0.8) / 10); nc.autoLeft = (int)(10 - (ct - 0.8) + 0.999); if (nc.autoLeft > 10) nc.autoLeft = 10; }
  float in = pv_ease(t / 0.55); gfx_opacity_push(in); gfx_offset_push(14 * (1 - in), 0);
  ui_next_card(x + w - 10, y + h - 8, s, &nc, NULL, NULL, NULL, NULL); gfx_offset_pop(); gfx_opacity_pop();
  gfx_clip_pop(); }
/* Skip intro and recap: the opening's corner, the pill as the player draws it, and a hairline marking the intro under
   it. Auto: the accent fills the pill, then the film jumps past the intro; Show: the pill lit, OK pressed, then the
   jump; Off: nothing comes, the opening plays through */
static void pv_skip_scene(float x, float y, float w, float h, double t, int live, int mode, double t0) {
  float s = 0.3f;
  double L = 7.6, lt = live ? fmod(fmin(t, app_now() - t0) + 0.95, L) : 0.95, skipT = mode == 1 ? 3.7 : 3.9; /* (the still: the pill just come; focused, the scene goes on from there) */
  float jump = mode ? pv_ease((lt - skipT) / 0.35) : 0, back = pv_ease((lt - (L - 0.5)) / 0.5);
  gfx_clip_push(x, y, w, h);
  pv_corner("demo1.bg.webp", x, y, w, h, 1); if (jump > 0) pv_corner("demo3.bg.webp", x, y, w, h, jump * (1 - back)); pv_frame_edge(x, y, w, h);
  float bx = x + 12, bw = w - 24, by = y + h - 11, bh = 3, i0 = 0.14f, i1 = 0.62f; /* the line: the intro marked, where it plays */
  float p = mode ? (float)(i0 + 0.04f + (lt < skipT ? lt : skipT) * 0.03) : (float)(i0 + 0.04f + lt * 0.075);
  if (mode) p = p + (i1 + 0.03f - p) * jump; p = p + (i0 + 0.04f - p) * back; if (p > 1) p = 1;
  gfx_rrect(bx, by, bw, bh, bh / 2, WHITE_A(70)); gfx_rrect(bx + bw * i0, by, bw * (i1 - i0), bh, bh / 2, col_alpha(ACC2 | 0xff000000u, 0.8f)); gfx_rrect(bx, by, bw * p, bh, bh / 2, WHITE_A(225));
  gfx_circle(bx + bw * p, by + bh / 2, 3.5f, WHITE_A(255));
  if (mode) { float ap = pv_ease((lt - 0.6) / 0.3) * (1 - pv_ease((lt - skipT) / 0.22));
    if (ap > 0.001f) { const char *lb = T("Skip intro"); float pw = ui_pill_width(s, lb, "p_skip"), ph = ui_pill_height(s), px = x + w - 10 - pw, py = by - 8 - ph + 4 * (1 - pv_ease((lt - 0.6) / 0.3));
      gfx_opacity_push(ap);
      if (mode == 1) ui_pill(px, py, pw, s, lb, "p_skip", 0, pv_ease((lt - 0.95) / (skipT - 0.95)), -1); /* Auto: the accent fills it, then it skips */
      else { ui_pill(px, py, pw, s, lb, "p_skip", 1, -1, -1); /* Show: lit, waiting for OK, then OK pressed */
        float press = pv_ease((lt - (skipT - 0.3)) / 0.12) * (1 - pv_ease((lt - (skipT - 0.1)) / 0.15)); if (press > 0) gfx_rrect(px, py, pw, ph, ph / 2, WHITE_A((int)(90 * press))); }
      gfx_opacity_pop(); } }
  gfx_clip_pop(); }
/* the way chosen changed: the new scene from its start, fading in over the old one (which goes on meanwhile) */
static void pv_skip(float x, float y, float w, float h, double t, int live) {
  const char *m = store_get("skipIntro", "auto"); int mode = !strcmp(m, "off") ? 0 : !strcmp(m, "show") ? 2 : 1;
  static int cur = -1, prev = -1; static double curT0, prevT0, at = -10; double now = app_now();
  if (cur < 0) { cur = mode; curT0 = now; } else if (mode != cur) { prev = cur; prevT0 = curT0; cur = mode; curT0 = at = now; }
  float e = pv_ease((now - at) / 0.32);
  if (e < 1 && prev >= 0) pv_skip_scene(x, y, w, h, t, live, prev, prevT0);
  if (e < 1) gfx_opacity_push(e); pv_skip_scene(x, y, w, h, t, live, cur, curT0); if (e < 1) gfx_opacity_pop(); }
static void pv_draw(int kind, float x, float y, float w, float h, float a, int live) {
  if (a <= 0.001f || !kind) return; gfx_opacity_push(a); double t = live ? app_now() - pvKindFocusAt[kind] : 0;
  if (kind == 1) pv_next(x, y, w, h, t + 0.6); /* (the still: the card come in; focused, it counts down from there) */
  else pv_skip(x, y, w, h, t, live);
  gfx_opacity_pop(); }
/* Language: what a TMDB key brings, at a glance. One film as the app shows it without a key (English) and with
   one (the app's language; French shows the idea when the app is in English); every few seconds the right card's
   words sweep from English into the language, an accent line running ahead of them */
static int draw_jf_avatar(const char *profId, float cx, float cy, float d) {
  char au[640];
  if (!jf_user_avatar_url(profId, au, sizeof au) || !au[0]) return 0;
  float asp = 0; GLuint t = img_get(au, 256, 256, &asp);
  if (!t || !(asp > 0)) return 0;
  float u0, v0, u1, v1; img_cover_uv(asp, 1.0f, 0, &u0, &v0, &u1, &v1);
  gfx_image(t, cx - d / 2, cy - d / 2, d, d, d / 2, WHITE_A(255), u0, v0, u1, v1);
  gfx_ring(cx - d / 2, cy - d / 2, d, d, d / 2, 1.5f, WHITE_A(50));
  return 1;
}
/* Log out's page: who is signed in, to read only (Log out under it is the one thing to press) */
static void figure(const char *v, const char *cap, float x, float y, int al, float vpx) { text_draw(v, x, y, (int)vpx, 800, WHITE_A(250), -0.6f, 0, al); char u[64]; snprintf(u, sizeof u, "%s", cap); text_upper(u, sizeof u); text_draw(u, x, y + text_line_height((int)vpx) + 2, 18, 700, WHITE_A(140), 1.2f, 0, al); }
static void thousands(long v, char *out, size_t cap) { char b[32]; snprintf(b, sizeof b, "%ld", v); int n = (int)strlen(b), k = 0; size_t o = 0; for (int i = 0; i < n && o + 2 < cap; i++) { out[o++] = b[i]; k = n - 1 - i; if (k && k % 3 == 0) out[o++] = ','; } out[o] = 0; }
static void preview_acct(float x, float y, float w) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, ar = rtl ? ALIGN_LEFT : ALIGN_RIGHT; float pad = 8;
  const char *em = sb_user_email();
  /* the person */
  float R = 60, ax = rtl ? x + w - pad - 2 * R : x + pad, ay = y + 14, cx = ax + R, cy = ay + R;
  gfx_shadow(ax, ay + 10, 2 * R, 2 * R, R, 36, BLACK_A(110));
  if (!draw_jf_avatar(profiles_active(), cx, cy, 2 * R)) {
    gfx_rrect_v(ax, ay, 2 * R, 2 * R, R, ACC2 | 0xff000000u, ACC | 0xff000000u);
    char ini[8] = "?"; if (em && *em) { ini[0] = (char)toupper((unsigned char)em[0]); ini[1] = 0; }
    text_draw(ini, cx, cy - text_line_height(58) / 2.0f, 58, 800, WHITE_A(255), 0, 0, ALIGN_CENTER);
  }
  char libn[16], adn[16]; { int n = 0; const cJSON *it; cJSON *l = store_node("lib"); if (cJSON_IsObject(l)) cJSON_ArrayForEach(it, l) if (!cJSON_IsTrue(cJSON_GetObjectItem(it, "removed")) && !cJSON_IsTrue(cJSON_GetObjectItem(it, "temp"))) n++; thousands(n, libn, sizeof libn); }
  { const cJSON *v = store_node("jfViews"); snprintf(adn, sizeof adn, "%d", cJSON_IsArray(v) ? cJSON_GetArraySize(v) : 0); }
  /* the two figures on the far side, then the words in what is left */
  float fw0 = fmaxf(text_width(libn, 46, 800, -0.6f), text_width(T("Library"), 18, 700, 1.2f) + 8), fw1 = fmaxf(text_width(adn, 46, 800, -0.6f), text_width(T("Libraries"), 18, 700, 1.2f) + 8), gap = 44, fy = cy - (text_line_height(46) + 2 + text_line_height(18)) / 2;
  float f1x = rtl ? x + pad : x + w - pad, f0x = rtl ? f1x + fw1 + gap : f1x - fw1 - gap;
  figure(adn, T("Libraries"), f1x, fy, ar, 46); figure(libn, T("Library"), f0x, fy, ar, 46);
  { float lx = rtl ? f1x + fw1 + gap / 2 : f1x - fw1 - gap / 2; gfx_rect(lx, fy + 8, 1, text_line_height(46) + 6, WHITE_A(30)); }
  float tx = rtl ? ax - 28 : ax + 2 * R + 28, tw = w - pad * 2 - 2 * R - 28 - fw0 - fw1 - gap - 40;
  float lh = text_line_height(36), bh = 36, ty = cy - (lh + 12 + bh) / 2;
  text_draw(em && *em ? em : T("Signed in"), tx, ty, 36, 800, WHITE_A(255), -0.6f, tw, al);
  { const char *bl = T("Jellyfin account"), *bi = "set_acct"; float is = 18, bw = 14 + is + 8 + text_width(bl, 19, 700, 0.3f) + 16, bx = rtl ? tx - bw : tx, by = ty + lh + 12;
    gfx_rrect(bx, by, bw, bh, bh / 2, WHITE_A(14)); gfx_ring(bx, by, bw, bh, bh / 2, 1, WHITE_A(30));
    uint32_t bc = WHITE_A(215); float ix = rtl ? bx + bw - 14 - is : bx + 14; icon_draw(bi, ix, by + bh / 2 - is / 2, is, bc);
    text_draw(bl, rtl ? ix - 8 : ix + is + 8, by + bh / 2 - text_line_height(19) / 2.0f, 19, 700, bc, 0.3f, 0, al);
    const char *srv = jf_server_url();
    if (srv[0]) { float sx = rtl ? bx - 18 : bx + bw + 18; text_draw(srv, sx, by + bh / 2 - text_line_height(20) / 2.0f, 20, 600, WHITE_A(150), 0, tw - bw - 18, al); } }
}
/* Appearance: the page in the chosen colour (its two glows, a lit row, the player's bar) over a title from Home, and the
   colours to choose from on a glass strip, the ring gliding to the one chosen. "From the logo" and "From the artwork":
   titles from Home in turn, each giving its own colour, a few drops of it flowing from its picture into the page */
static Tween lookShift; /* the page's row moving aside for the title's picture (the dynamic modes) */
static Item lookIt[4]; static char lookLogo[4][512]; static int lookN = -1; static Tween lookSel; static int lookSelSet; static uint32_t lookFrom[2], lookTo[2]; static double lookAt; static int lookCur = -1;
static void preview_look(float x, float y, float w, float h) {
  const char *a = store_get("accent", "logo"); int rtl = app_rtl(), dyn = !strcmp(a, "logo") || !strcmp(a, "adaptive"), logoMode = !strcmp(a, "logo"); float t = (float)app_now();
  if (lookN <= 0) { static double tried; if (app_now() - tried > 1.5) { char rn[8]; tried = app_now(); lookN = board_sample(lookIt, 4, rn, 0); for (int i = 0; i < lookN; i++) sb_logo_of(&lookIt[i], lookLogo[i], sizeof lookLogo[i]); } }
  /* the colour shown: the accent, or (dynamic) each title's own in turn; a title still being read keeps the last one */
  static const uint32_t STAND[4][2] = { { 0xffe0634a, 0xffffa38f }, { 0xff3d8bfd, 0xff9cc4ff }, { 0xff19b38a, 0xff7fe3c6 }, { 0xffd4a017, 0xfff3d27a } }; /* (while a title's own colour is read) */
  uint32_t c1 = ACC | 0xff000000u, c2 = ACC2 | 0xff000000u; int ti = -1; float ph = 0;
  if (dyn && lookN > 0) { ti = (int)(t / 3.4f) % lookN; ph = fmodf(t, 3.4f) / 3.4f; uint32_t tc[4];
    if (ti != lookCur) { lookFrom[0] = lookTo[0] ? lookTo[0] : c1; lookFrom[1] = lookTo[1] ? lookTo[1] : c2; lookCur = ti; lookAt = app_now(); }
    if (accent_tint_of(lookIt[ti].id, lookIt[ti].poster, lookLogo[ti], tc)) { lookTo[0] = 0xff000000u | tc[0]; lookTo[1] = 0xff000000u | tc[1]; }
    else { lookTo[0] = STAND[ti % 4][0]; lookTo[1] = STAND[ti % 4][1]; }
    float e = ease_apply(EASE_IN_OUT, (float)(app_now() - lookAt - 0.6f) / 0.8f); c1 = col_mix(lookFrom[0], lookTo[0], e); c2 = col_mix(lookFrom[1], lookTo[1], e); }
  prev_frame(x, y, w, h, 0.72f);
  gfx_clip_push(x, y, w, h);
  gfx_glow_round(x - w * 0.35f + 30 * sinf(t * 0.6f), y - h * 0.9f, w * 0.9f, h * 2.2f, col_alpha(col_mix(c1, 0xffffffffu, 0.1f), 0.42f), x, y, w, h, 18); /* (inside the corners) */
  gfx_glow_round(x + w * 0.45f - 30 * cosf(t * 0.5f), y - h * 0.2f, w * 0.9f, h * 2.2f, col_alpha(c1, 0.3f), x, y, w, h, 18);
  float sh = 64, sy = y + h - 16 - sh, mid = y + (sy - y) / 2, rh = 56, top = mid - rh / 2, artW = 100, ah = artW * 1.5f;
  tween_to(&lookShift, ti >= 0 ? 1.0f : 0.0f, 0.4f, GLIDE_EASE); tween_tick(&lookShift, app_dt());
  float mx = x + 28 + (artW + 30) * lookShift.v * (rtl ? 0 : 1);
  if (ti >= 0) { /* the title whose colour it is (its poster, or its logo), coming in, then its colour flowing out of it */
    const Item *it = &lookIt[ti]; float axp = rtl ? x + w - 28 - artW : x + 28, atop = mid - ah / 2, in = ease_apply(EASE_OUT, ph / 0.1f), out2 = ph > 0.95f ? (ph - 0.95f) / 0.05f : 0, fl = 4 * sinf(t * 1.6f);
    float top0 = top; top = atop; /* (the picture's own top) */
    gfx_opacity_push(in * (1 - out2) * lookShift.v); gfx_offset_push((rtl ? 1 : -1) * 24 * (1 - in), fl);
    if (logoMode) { float asp; GLuint lt = lookLogo[ti][0] ? img_get(lookLogo[ti], 300, 120, &asp) : 0; float lw = artW + 40, lh2 = 0;
      if (lt && asp > 0) { lh2 = lw / asp; if (lh2 > ah) { lh2 = ah; lw = lh2 * asp; } gfx_image(lt, axp + artW / 2 - lw / 2, top + ah / 2 - lh2 / 2, lw, lh2, 0, WHITE_A(255), 0, 0, 1, 1); }
      else text_draw_wrapped(it->name, axp + artW / 2, top + ah / 2 - 30, artW + 30, 2, 26, 800, WHITE_A(255), -0.4f, ALIGN_CENTER, 30); }
    else { char pu[512]; GLuint pt = sb_poster_of(it, pu, sizeof pu)[0] ? img_get_shaped(pu, (int)artW, (int)ah, 10, 0) : 0; /* the poster alone: no badges */
      gfx_shadow(axp, top + 8, artW, ah, 10, 18, BLACK_A(120)); if (!ph_picture(pt, axp, top, artW, ah, 10, WHITE_A(255))) ph_box(axp, top, artW, ah, 10); gfx_ring(axp, top, artW, ah, 10, 2, col_alpha(c1, 0.9f)); }
    gfx_offset_pop(); gfx_opacity_pop();
    float u = (ph - 0.2f) / 0.35f; if (u > 0 && u < 1.3f) for (int k = 0; k < 6; k++) { float uu = u - k * 0.07f; if (uu <= 0 || uu >= 1) continue; float e = ease_apply(EASE_IN_OUT, uu);
        float sx = axp + artW / 2, sy2 = top + ah / 2, ex = rtl ? axp - 70 : axp + artW + 70, ey = mid, px2 = sx + (ex - sx) * e, py2 = sy2 + (ey - sy2) * e - 44 * sinf(3.14159f * e);
        gfx_circle(px2, py2, 8 - k, col_alpha(lookTo[0], 1 - 0.14f * k)); }
    top = top0; }
  /* a small copy of the app in the colour (a picture only: tagged Preview, its pieces small): the tabs with the
     accent under the current one, then a Play button, a switch, a season chip and the player's bar */
  float mw = x + w - 28 - mx - (rtl ? (artW + 30) * lookShift.v : 0), pulse = ti >= 0 ? 1 + 0.05f * sinf(3.14159f * (ph < 0.5f ? 0 : (ph - 0.5f) / 0.3f > 1 ? 1 : (ph - 0.5f) / 0.3f)) : 1;
  { const char *pv = T("Preview"); float tw2 = text_width(pv, 18, 700, 1.2f) + 24, tx2 = rtl ? x + 14 : x + w - 14 - tw2; /* (the free corner) */
    lglass_shell(tx2, y + 12, tw2, 30, 15, BLACK_A(120), 0.9f); text_draw(pv, tx2 + tw2 / 2, y + 27 - text_line_height(18) / 2.0f, 18, 700, WHITE_A(220), 1.2f, 0, ALIGN_CENTER); }
  /* the bar, as the app draws it: one piece of liquid glass behind the three tabs, a light wandering it and bending the
     picture under it, and the focus gliding from tab to tab as accent glass that stretches as it goes */
  static const char *TB[3] = { "Discover", "Home", "Library" }; float tbw[3], tot = 0; for (int i = 0; i < 3; i++) { tbw[i] = text_width(T(TB[i]), 20, 700, 0) + 28; tot += tbw[i]; }
  float txx = mx + mw / 2 - tot / 2, tyy = y + 30, ch = 40, cx0 = txx - 6, cwid = tot + 12; GLuint gt = prev_glass(w, h);
  { float su = 0.5f + 0.4f * (0.55f * sinf(t * 0.27f) + 0.3f * sinf(t * 0.43f + 2.0f) + 0.15f * sinf(t * 0.71f + 4.4f)), svv = 0.32f + 0.1f * sinf(t * 0.33f + 1.0f);
    gfx_shadow(cx0, tyy - ch / 2 + 6, cwid, ch, ch / 2, 20, BLACK_A(64));
    if (gt) { gfx_liquid_spot(su, svv, 1.0f); prev_liquid(gt, x, y, w, h, cx0, tyy - ch / 2, cwid, ch, fminf(ch * 0.5f, 16), 0); gfx_rrect(cx0, tyy - ch / 2, cwid, ch, ch / 2, RGBA(10, 10, 16, 18)); }
    lglass_light(su - 0.12f); lglass_shell(cx0, tyy - ch / 2, cwid, ch, ch / 2, 0, 0.85f); lglass_light(0);
    gfx_rrect(cx0, tyy - ch / 2, cwid, ch, ch / 2, col_alpha(c1, 0.08f)); }
  { static Tween fx, fw; static float sv, lx; static int seen; int fi = (int)(t / 2.2f) % 3; float px = txx; for (int i = 0; i < fi; i++) px += tbw[i]; /* the focus moves on every 2.2 s */
    if (!seen) { tween_set(&fx, px); tween_set(&fw, tbw[fi]); seen = 1; } else { if (fx.to != px) tween_to(&fx, px, 0.32f, GLIDE_EASE); if (fw.to != tbw[fi]) tween_to(&fw, tbw[fi], 0.32f, GLIDE_EASE); } tween_tick(&fx, app_dt()); tween_tick(&fw, app_dt());
    float x0 = lx; lglass_stretch(&sv, &lx, fx.v, app_dt()); float dir = fx.v > x0 ? 1 : fx.v < x0 ? -1 : 0, sw = fw.v * (1 + 0.22f * sv), sh = 34 * (1 - 0.10f * sv), ppx = fx.v + fw.v / 2 - sw / 2, ppy = tyy - sh / 2;
    if (gt) prev_liquid(gt, x, y, w, h, ppx, ppy, sw, sh, fminf(sh * 0.6f, 20) * (1 + 0.25f * sv), -dir * sv * 4.0f / w);
    gfx_rrect_v(ppx, ppy, sw, sh, sh / 2, col_alpha(c2, 0.46f), col_alpha(c1, 0.36f)); gfx_rrect_v(ppx, ppy, sw, sh, sh / 2, WHITE_A(40), WHITE_A(0)); gfx_ring(ppx, ppy, sw, sh, sh / 2, 1.2f, WHITE_A(70));
    float tx3 = txx; for (int i = 0; i < 3; i++) { int f = i == fi; text_draw(T(TB[i]), tx3 + tbw[i] / 2, tyy - text_line_height(20) / 2.0f, 20, f ? 700 : 500, f ? WHITE_A(250) : WHITE_A(170), 0, 0, ALIGN_CENTER); tx3 += tbw[i]; } }
  const char *pl = T("Play"), *sn = T1("Season {n}", "n", "1"); float plw = 40 + text_width(pl, 20, 700, 0) + 18, snw = text_width(sn, 18, 600, 0) + 30;
  float ey = mid - 6, eh = 40, ex = mx + mw / 2 - (plw + 18 + 46 + 18 + snw) / 2; /* centred under the tabs */
  gfx_scale_push(pulse, pulse, mx + mw / 2, ey);
  { float pw = plw; gfx_rrect(ex, ey - eh / 2, pw, eh, eh / 2, c1); icon_draw("play", ex + 14, ey - 10, 20, WHITE_A(255)); text_draw(pl, ex + 40, ey - text_line_height(20) / 2.0f, 20, 700, WHITE_A(255), 0, 0, ALIGN_LEFT); ex += pw + 18; }
  { gfx_rrect(ex, ey - 13, 46, 26, 13, c1); gfx_circle(ex + 46 - 13, ey, 10, WHITE_A(255)); ex += 46 + 18; } /* a switch, on */
  { float cw2 = snw; gfx_rrect(ex, ey - 16, cw2, 32, 16, WHITE_A(24)); gfx_ring(ex, ey - 16, cw2, 32, 16, 2, c2); text_draw(sn, ex + cw2 / 2, ey - text_line_height(18) / 2.0f, 18, 600, WHITE_A(240), 0, 0, ALIGN_CENTER); ex += cw2 + 22; }
  gfx_scale_pop();
  /* the player's bar, small: its play mark, the times, the progress in the colour */
  float by = ey + 46, bx0 = mx, bw0 = mw, bp = 0.3f + 0.5f * (0.5f + 0.5f * sinf(t * 0.8f));
  icon_draw("p_pause", bx0, by - 9, 18, WHITE_A(220)); text_draw("1:02:15", bx0 + 26, by - text_line_height(16) / 2.0f, 16, 600, WHITE_A(200), 0, 0, ALIGN_LEFT);
  float tbx = bx0 + 100, tbw2 = bw0 - 100 - 64; gfx_rrect(tbx, by - 2, tbw2, 4, 2, WHITE_A(51)); gfx_rrect_h(tbx, by - 2, tbw2 * bp, 4, 2, c1, c2); gfx_circle(tbx + tbw2 * bp, by, 6, WHITE_A(255));
  text_draw("-38:41", bx0 + bw0, by - text_line_height(16) / 2.0f, 16, 600, WHITE_A(170), 0, 0, ALIGN_RIGHT);
  /* the colours: the ring glides to the one chosen, the chosen one grows */
  int sel = 0; for (int i = 0; i < 20; i++) if (!strcmp(ACCENT_OPTS[i].v, a)) sel = i;
  if (!lookSelSet) { tween_set(&lookSel, (float)sel); lookSelSet = 1; } else if (lookSel.to != sel) tween_to(&lookSel, (float)sel, 0.32f, GLIDE_EASE); tween_tick(&lookSel, app_dt());
  gfx_rrect(x + 14, sy, w - 28, sh, 32, RGBA(18, 16, 26, 200)); gfx_ring(x + 14, sy, w - 28, sh, 32, 1, WHITE_A(36));
  float step = (w - 28 - 40) / 20.0f, ccy = sy + sh / 2;
  #define SWX(i) (rtl ? x + w - 34 - step / 2 - (i) * step : x + 34 + step / 2 + (i) * step)
  for (int i = 0; i < 20; i++) { float near = 1 - fabsf(i - lookSel.v); near = near < 0 ? 0 : near; float ccx = SWX(i), r = 12 + 4 * near;
    if (i == 0) gfx_rrect_h(ccx - r, ccy - r, 2 * r, 2 * r, r, RGB(0xff, 0xc3, 0x71), RGB(0xff, 0x5f, 0x6d));
    else if (i == 1) gfx_rrect_h(ccx - r, ccy - r, 2 * r, 2 * r, r, RGB(0xff, 0x8e, 0x6f), RGB(0x76, 0xa8, 0xe8));
    else if (i == 19) { gfx_rrect_v(ccx - r, ccy - r, 2 * r, 2 * r, r, RGB(0xd8, 0xdd, 0xe6), RGB(0x6a, 0x72, 0x85)); gfx_rrect_v(ccx - r * 0.8f, ccy - r * 0.9f, r * 1.6f, r * 0.9f, r * 0.45f, WHITE_A(90), WHITE_A(0)); gfx_ring(ccx - r, ccy - r, 2 * r, 2 * r, r, 1, WHITE_A(110)); } /* graphite: a little glass */
    else { extern const uint32_t *settings_accent_rgb(int); gfx_circle(ccx, ccy, r, 0xff000000u | settings_accent_rgb(i - 2)[0]); } }
  { float rx = SWX(0) + (SWX(19) - SWX(0)) * lookSel.v / 19.0f, r = 16; gfx_ring_out(rx - r, ccy - r, 2 * r, 2 * r, r, 3, WHITE_A(255)); } /* the ring, gliding */
  #undef SWX
  gfx_clip_pop();
  gfx_ring(x, y, w, h, 18, 1.5f, WHITE_A(40));
}
/* About: the app's icon, name, version and update state, then what the new version brings */
#define AB_ICO 140.0f
static float about_hd(void) { float b = text_line_height(46) + 4 + text_line_height(28) + 14 + 16 + text_line_height(26); return b > AB_ICO ? b : AB_ICO; } /* the head: icon and words, centred */
static float about_h(void) {
  static float h; static unsigned ser = ~0u; static const char *lang; if (ser == update_serial() && lang == i18n_lang()) return h; /* measured once per change, not per frame */
  ser = update_serial(); lang = i18n_lang(); int n = update_note_count(); h = 28 + about_hd() + 28; if (n) { h += 22 + 20 + text_line_height(26) + 12; for (int i = 0; i < n; i++) h += text_wrap_count(update_note(i), CLW - 60 - 24, 3, 26, 400, 0) * 34 + 8; } return h; }
static void wn_focus(int a, int b) { (void)a; (void)b; S.zone = 1; wnBtn = 1; }
static void wn_act(int a, int b) { (void)a; (void)b; welcome_show_whatsnew(); }
static void preview_about(float x, float y, float w) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float h = about_h(); const char *av = update_avail(); int st = update_state();
  gfx_rrect(x, y, w, h, 18, RGB(0x1c, 0x1a, 0x24));
  static char icon[1100]; if (!icon[0]) snprintf(icon, sizeof icon, "file://%s/icon.png", plat_asset_dir());
  float ix = rtl ? x + w - 30 - AB_ICO : x + 30, asp; GLuint t = img_get(icon, 256, 256, &asp); if (t) gfx_image(t, ix, y + 28 + (about_hd() - AB_ICO) / 2, AB_ICO, AB_ICO, 0, WHITE_A(255), 0, 0, 1, 1);
  const char *stt = av ? T1("Version {v} is available", "v", av) : st == UPD_CHECKING ? T("Checking for updates…") : st == UPD_ERROR ? T("Could not check for updates") : T("Up to date");
  float sh = 16 + text_line_height(26), bh = text_line_height(46) + 4 + text_line_height(28) + 14 + sh, hd = about_hd(), ty = y + 28 + hd / 2 - bh / 2, tx = rtl ? ix - 30 : ix + AB_ICO + 30;
  text_draw("Jellyfin Origin", tx, ty, 46, 800, WHITE_A(255), -0.8f, 0, al); ty += text_line_height(46) + 4;
  text_draw(T1("Version {v}", "v", update_current()[0] ? update_current() : "…"), tx, ty, 28, 500, WHITE_A(200), 0, 0, al); ty += text_line_height(28) + 14;
  float sw = 40 + text_width(stt, 26, 700, 0), sx = rtl ? tx - sw : tx; gfx_rrect(sx, ty, sw, sh, sh / 2, av ? ACC : WHITE_A(24)); text_draw(stt, sx + 20, ty + sh / 2 - text_line_height(26) / 2.0f, 26, 700, av ? ACC_FG : WHITE_A(230), 0, 0, ALIGN_LEFT);
  { const char *wl = T("What\xe2\x80\x99s new"); float ww = 40 + 26 + 10 + text_width(wl, 26, 700, 0), wx = rtl ? sx - 14 - ww : sx + sw + 14; int f = wnBtn; /* the version's page again */
    if (f) { lglass_accent(wx, ty, ww, sh, sh / 2, 1); } else { gfx_rrect(wx, ty, ww, sh, sh / 2, WHITE_A(14)); gfx_ring(wx, ty, ww, sh, sh / 2, 1, WHITE_A(46)); }
    icon_draw("g_spark", wx + 18, ty + sh / 2 - 13, 26, f ? ACC_FG : ACC2); text_draw(wl, wx + 18 + 26 + 10, ty + sh / 2 - text_line_height(26) / 2.0f, 26, 700, f ? ACC_FG : WHITE_A(240), 0, 0, ALIGN_LEFT);
    hit_add(wx, ty, ww, sh, wn_focus, wn_act, 0, 0); }
  int n = update_note_count(); if (!n) return;
  float ny = y + 28 + about_hd() + 22; gfx_rect(x + 30, ny, w - 60, 1, WHITE_A(20)); ny += 20;
  text_draw(T1("What’s new in {v}", "v", av), rtl ? x + w - 30 : x + 30, ny, 26, 600, WHITE_A(230), 0, w - 60, al); ny += text_line_height(26) + 12;
  for (int i = 0; i < n; i++) { const char *nt = update_note(i); float lw = w - 60 - 24; int k = text_wrap_count(nt, lw, 3, 26, 400, 0);
    gfx_circle(rtl ? x + w - 30 - 6 : x + 30 + 6, ny + 17, 3.5f, WHITE_A(140));
    text_draw_wrapped(nt, rtl ? x + w - 30 - 24 : x + 30 + 24, ny + (34 - text_line_height(26)) / 2, lw, 3, 26, 400, WHITE_A(204), 0, al, 34); ny += k * 34 + 8; }
}
/* a USB notice: Playback, on the USB drive's row (there it is switched on) */
void settings_open_usb(void) { for (int i = 0; i < ncat; i++) if (cats[i].opts == playS) { int c = S.cat; S.cat = i; S.zone = 1; S.idx = iUsb; if (S.idx >= cats[i].n) S.idx = cats[i].n - 1; show_cat(i, i >= c ? 1 : -1); return; } }
void settings_open_keys(void) {}
void settings_dev_open(const char *spec) { /* (development: SB_OPEN="settings:<page>[:key=value;...]") */
  char b[300]; snprintf(b, sizeof b, "%s", spec); char *kv = strchr(b, ':'); if (kv) { *kv++ = 0; for (char *t = strtok(kv, ";"); t; t = strtok(NULL, ";")) { char *e = strchr(t, '='); if (e) { *e = 0; store_set(t, e + 1); } } }
  for (int i = 0; i < ncat; i++) if (!strcmp(cats[i].lb, b)) { S.cat = i; S.zone = cats[i].out || cats[i].go ? 0 : 1; S.idx = 0; show_cat(i, 1); return; } }
void settings_open_look_list(void) { openLookList = 1; app_go(SCR_SET, NULL, 1); }
void settings_open_about(void) { for (int i = 0; i < ncat; i++) if (cats[i].opts == supS) { int c = S.cat; S.cat = i; S.zone = 1; S.idx = 0; show_cat(i, i >= c ? 1 : -1); return; } }
static void cat_focus(int i, int b) { (void)b; int w = topNav.active; topNav.active = 0; if (S.cat != i) { int c = S.cat; S.cat = i; S.idx = 0; show_cat(i, i > c ? 1 : -1); w = 1; } if (w || S.zone != 0) S.zone = 0; }
static void opt_focus(int i, int b) { (void)b; int w = topNav.active; topNav.active = 0; if (S.cat != S.shown) return; if (w || S.zone != 1 || S.idx != i) { S.zone = 1; S.idx = i; } }
static void pick_focus(int i, int b) { (void)b; if (S.pick != i) S.pick = i; }
static void pick_outside(int a, int b) { (void)a; (void)b; close_pick(); }
/* text centred on a CSS line box of height L */
static void line(const char *s, float x, float y, float L, int px, int wt, uint32_t c, float tr, float maxW, int al) { text_draw(s, x, y + (L - text_line_height(px)) / 2, px, wt, c, tr, maxW, al); }
/* the edges of a scrolled list fade where there is more to see: the panel's own colour laid over them */
static void edge_fades(float x, float y, float w, float h, int top, int bottom) {
  if (top) gfx_rrect_v(x, y, w, 40, 0, RGBA(21, 19, 28, 170), RGBA(21, 19, 28, 0));
  if (bottom) gfx_rrect_v(x, y + h - 72, w, 72, 0, RGBA(21, 19, 28, 0), RGBA(21, 19, 28, 170));
}
/* a profile's card: its face (or Jellyfin avatar), its name, a lock when it has one; the one in use says so with a ring in its own
   colour. Focused it lifts a little and takes the face's colour, as the clock's glass does */
static Tween pcK[PROF_MAX + 2];
static void draw_pcard(const Setting *o, int i, float x, float y, float w, float h, int f, float nx, float ny) {
  float k = i < PROF_MAX + 2 ? (tween_to(&pcK[i], f ? 1 : 0, 0.22f, EASE_CSS_EASE), tween_tick(&pcK[i], app_dt()), pcK[i].v) : (float)f; x += nx; y += ny;
  const Profile *p = !strncmp(o->k, "__prof:", 7) ? profiles_get(o->k + 7) : NULL; float cx = x + w / 2, fd = 112, fy = y + 30 + fd / 2;
  uint32_t g = p ? face_glow(p->seed, p->pal) | 0xff000000u : ACC | 0xff000000u;
  float s = 1 + 0.035f * k; gfx_scale_push(s, s, cx, y + h / 2);
  gfx_rrect(x, y, w, h, 26, col_mix(WHITE_A(12), WHITE_A(22), k));
  if (k > 0.01f) { gfx_opacity_push(k); gfx_rrect_v(x, y, w, h, 26, col_alpha(g, 0.42f), col_alpha(g, 0.14f)); gfx_ring(x, y, w, h, 26, 2, col_alpha(col_mix(g, 0xffffffffu, 0.35f), 0.9f)); gfx_opacity_pop(); }
  if (p) { int on = !strcmp(p->id, profiles_active());
    if (on) gfx_ring_out(cx - fd / 2 - 6, fy - fd / 2 - 6, fd + 12, fd + 12, fd / 2 + 6, 3, col_alpha(col_mix(g, 0xffffffffu, 0.25f), 0.95f)); /* (the one in use: a ring in its colour) */
    gfx_shadow(cx - fd / 2, fy - fd / 2 + 10, fd, fd, fd / 2, 28, BLACK_A(70));
    if (!draw_jf_avatar(p->id, cx, fy, fd)) face_draw(p->seed, p->pal, cx, fy, fd, NULL, 1);
    if (i < PROF_MAX + 2) { float ax = cx - fd / 2, ay = fy, bx = cx + fd / 2, by = fy; gfx_xform_point(&ax, &ay); gfx_xform_point(&bx, &by); float g = gfx_scale(); pcFx[i] = (ax + bx) / 2 / g; pcFy[i] = ay / g; pcFd[i] = fabsf(bx - ax) / g; }
    if (profiles_locked(p->id)) { float bx = cx + fd * 0.36f, by = fy + fd * 0.36f; gfx_circle(bx, by, 19, RGBA(30, 27, 40, 235)); icon_draw("pf_lock", bx - 12, by - 12, 24, WHITE_A(230)); } /* (locked: a small lock on the face's corner) */
    char nm[64]; profiles_short(o->lb, nm, sizeof nm); text_draw(nm, cx, y + 30 + fd + 22, 30, k > 0.5f ? 700 : 600, col_mix(WHITE_A(200), WHITE_A(255), k), 0, w - 28, ALIGN_CENTER); }
  else { /* Add: a dotted circle with a plus */
    uint32_t c = col_mix(WHITE_A(110), WHITE_A(235), k); float r = fd / 2 - 4;
    for (int d = 0; d < 28; d++) { float a = d * 6.2832f / 28; gfx_circle(cx + cosf(a) * r, fy + sinf(a) * r, 2.6f, c); }
    gfx_rect(cx - 20, fy - 2.5f, 40, 5, c); gfx_rect(cx - 2.5f, fy - 20, 5, 40, c);
    text_draw(T(o->lb), cx, y + 30 + fd + 22, 30, k > 0.5f ? 700 : 600, col_mix(WHITE_A(170), WHITE_A(255), k), 0, w - 28, ALIGN_CENTER); }
  gfx_scale_pop(); }
static void draw_row(const Setting *o, int i, float x, float y, float h, int f, float nx, float ny) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, ar = rtl ? ALIGN_LEFT : ALIGN_RIGHT; RowA *r = &S.ra[i];
  float L = rtl ? x + CLW - 24 : x + 24, R = rtl ? x + 24 : x + CLW - 24; L += nx; R += nx; y += ny;
  float fk = r->fk.v; /* (how focused: the colours turn with the highlight) */
  if (pv_kind(o)) { /* a preview row: its screen on the far side (playing while focused, a still a little dimmer otherwise), its value left of it */
    float sx = rtl ? R : R - PVR_W, sy = y + (h - PVR_H) / 2; gfx_opacity_push(0.8f + 0.2f * fk); /* (the still, then the scene playing over it as the focus comes; going, it fades back to the still) */
    if (fk < 0.999f) pv_draw(pv_kind(o), sx, sy, PVR_W, PVR_H, 1, 0); if (fk > 0.001f) pv_draw(pv_kind(o), sx, sy, PVR_W, PVR_H, fk, 1); gfx_opacity_pop();
    R += rtl ? PVR_W + 24 : -(PVR_W + 24); }
  const RowC *rc = i < MAXROWS ? row_c(o, i) : NULL; if (!rc) return;
  int busy = rc->busy, sw = is_switch(o) && !busy; float rw = rc->rw[f ? 1 : 0], tw = CLW - 48 - rw;
  uint32_t lc = col_mix(o->action ? ACC3 : WHITE_A(255), ACC_FG, fk), dc = col_mix(WHITE_A(199), col_alpha(ACC_FG, 0.85f), fk);
  int trk = !strncmp(o->k, "__lang:", 7);
  if (trk && !strcmp(o->k + 7, store_get("uiLang", "auto"))) icon_draw("check", rtl ? R : R - 28, y + h / 2 - 14, 28, col_mix(ACC3, ACC_FG, fk)); /* (the language in use) */ if (trk) lc = col_mix(WHITE_A(255), ACC_FG, fk);
  if (!strcmp(o->k, "__homeEdit") && !home_rows_only()) yh_draw(R, y + h / 2, dc, rtl);
  if (o->off) { lc = col_mix(WHITE_A(110), WHITE_A(235), fk); dc = col_mix(WHITE_A(96), WHITE_A(200), fk); }
  if (o->danger) { lc = col_mix(RGB(0xef, 0x8f, 0x8a), WHITE_A(255), fk); gfx_rect(x + 24, y - ROWGAP / 2.0f - 9, CLW - 48, 1, WHITE_A(40)); /* (a line above it, as over Log out) */
    icon_draw("set_out", rtl ? L - 30 : L, y + h / 2 - 15, 30, lc); L += rtl ? -46 : 46; tw -= 46; } /* greyed: dim, but plain to read when focused (on a neutral highlight) */
  /* the words: changed ones fade in where they stand */
  float tk = since(r->txAt) < 0.3f ? ease_apply(EASE_SNAP, since(r->txAt) / 0.3f) : 1; if (tk < 1) { gfx_opacity_push(tk); gfx_offset_push(0, 5 * (1 - tk)); }
  if (o->sub) { /* joined to the row above: a thin line down from it that turns in towards the words */
    float d = rtl ? -1 : 1, gx = L + d * 12, ey = y + 16 + 17, rr = 12, top = y - 2, ex = L + d * (SUBIN - 10); uint32_t jc = col_mix(WHITE_A(92), col_alpha(ACC, 0.95f), fk);
    gfx_rrect(gx - 1, top, 2, ey - rr - top, 1, jc);
    for (int k = 0; k <= 14; k++) { float t = k * 1.5708f / 14; gfx_circle(gx + d * (rr - rr * cosf(t)), ey - rr + rr * sinf(t), 1, jc); } /* the turn */
    gfx_rrect(rtl ? ex : gx + rr, ey - 1, fabsf(ex - (gx + d * rr)), 2, 1, jc);
    L += rtl ? -SUBIN : SUBIN; tw -= SUBIN; }
  line(o->raw ? o->lb : T(o->lb), L, y + 16, 34, o->sub ? 26 : 28, 600, lc, -0.2f, tw, al);
  if (o->ds[0] && keep_ds(o)) { text_draw_wrapped(o->raw ? o->ds : T(o->ds), L, y + 16 + 34 + 4 + (DS_LH - text_line_height(DS_PX)) / 2, tw, 3, DS_PX, 400, dc, 0, al, DS_LH); }
  if (tk < 1) { gfx_offset_pop(); gfx_opacity_pop(); }
  if (busy) { /* testing: the speed so far, large, counting as it comes, and a ring filling over the ~7.6 s with a bright head */
    static float shown; float live = (float)best_speed_live(), k = clampf((float)best_speed_since() / 7.6f, 0, 1); if (live <= 0) shown = 0; else shown += (live - shown) * fminf(1, app_dt() * 5);
    uint32_t ac = f ? ACC_FG : ACC3, dim = f ? col_alpha(ACC_FG, 0.25f) : WHITE_A(36); float r = 22, cx = rtl ? R + r : R - r, cy = y + h / 2;
    for (int d = 0; d < 48; d++) { float an = -1.5708f + d * 6.2832f / 48; gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 2.2f, dim); } /* the track */
    float ke = ease_apply(EASE_IN_OUT, k); int nd = (int)(ke * 96); for (int d = 0; d <= nd; d++) { float an = -1.5708f + d * 6.2832f / 96; gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 2.6f, ac); }
    { float an = -1.5708f + ke * 6.2832f, pu = 0.5f + 0.5f * sinf((float)app_now() * 7); gfx_circle(cx + cosf(an) * r, cy + sinf(an) * r, 4.5f + 1.5f * pu, ac); } /* its head, breathing */
    float ux = rtl ? cx + r + 18 : cx - r - 18; const char *un = T("Mbps"); float uw = text_width(un, 22, 600, 0);
    text_draw(un, ux, cy + 4, 22, 600, f ? col_alpha(ACC_FG, 0.75f) : WHITE_A(160), 0, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT);
    char nb[16]; if (shown > 0) snprintf(nb, sizeof nb, shown < 10 ? "%.1f" : "%.0f", shown); else snprintf(nb, sizeof nb, "%s", (int)(app_now() * 3) % 3 == 0 ? "\xc2\xb7" : (int)(app_now() * 3) % 3 == 1 ? "\xc2\xb7\xc2\xb7" : "\xc2\xb7\xc2\xb7\xc2\xb7");
    float nx2 = rtl ? ux + uw + 8 : ux - uw - 8; text_draw(nb, nx2, cy - text_line_height(44) / 2 - 2, 44, 800, f ? ACC_FG : WHITE_A(255), -0.5f, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT); }
  else if (sw) { /* a glass switch: on a focused (accent) row the track turns white glass and the knob takes the accent */
    float sx = rtl ? R : R - 64, sy = y + h / 2 - 18, kk = r->swK.v, kc = r->swC.v; /* the knob goes right when on, in either direction (as the page) */
    lglass_switch(sx, sy, 64, 36, kk, kc, f); /* glass, as the bar and the player */
    if (!strcmp(o->k, "seekPreviews")) { /* the previews' hint, in front of the switch */
      const char *hn = T("Trickplay / Direct Play"); float used = text_width(o->raw ? o->lb : T(o->lb), 28, 600, -0.2f), room = CLW - 48 - rw - used - 32, hx = rtl ? R + 64 + 22 : R - 64 - 22;
      if (room > 120) line(hn, hx, y + h / 2 - 17, 34, 22, 500, col_mix(WHITE_A(150), col_alpha(ACC_FG, 0.8f), fk), 0, room, rtl ? ALIGN_LEFT : ALIGN_RIGHT); } }
  else if (!o->action && !o->info) { /* the value, and under it where it stands among its choices: a dot each, the chosen one long (a short track for a long list); one changed with Left / Right slides in from that side and the long dot glides to it */
    const char *vt = rc->vt; int n = o->nopts, ci = -1; for (int j = 0; j < n && ci < 0; j++) if (o->opts && o->opts[j].v && !strcmp(o->opts[j].v, cur_val(o))) ci = j;
    int dots = !o->off && !o->multi && strcmp(o->k, "__jfSyncPlay") && n >= 2 && ci >= 0; float vy = y + h / 2 - 17 - (dots ? 8 : 0), ve = since(r->vAt), vw = rc->vw;
    uint32_t vc = o->off ? col_mix(WHITE_A(87), WHITE_A(200), fk) : col_mix(ACC3, ACC_FG, fk);
    float vx = R; float va = 1, vd = 0;
    if (r->vDir && ve < 0.18f) { float e = ease_apply(EASE_SNAP, ve / 0.18f); va = e; vd = 16 * r->vDir * (1 - e) * (rtl ? -1 : 1); } else if (!r->vDir && ve < 0.2f) va = ease_apply(EASE_CSS_EASE, ve / 0.2f);
    if (va < 1) gfx_opacity_push(va); line(vt, vx + vd, vy, 34, 26, font_wt(o, cur_val(o), 600), vc, 0, 0, ar); if (va < 1) gfx_opacity_pop();
    if (dots) { if (!r->dotOn) { r->dotOn = 1; r->dotP = (float)ci; } r->dotP += (ci - r->dotP) * fminf(1, app_dt() * 16); if (fabsf(ci - r->dotP) < 0.002f) r->dotP = (float)ci;
      uint32_t on = col_mix(ACC3, ACC_FG, fk), offc = col_mix(WHITE_A(56), col_alpha(ACC_FG, 0.3f), fk); float dy = y + h / 2 + 13;
      if (n <= 7) { float dw = 6, lw = 16, g = 5, tot = (n - 1) * (dw + g) + lw, x0 = rtl ? R : R - tot, xx = 0;
        for (int j = 0; j < n; j++) { float k = fmaxf(0, 1 - fabsf(j - r->dotP)), w = dw + (lw - dw) * k, dx = rtl ? x0 + tot - xx - w : x0 + xx; gfx_rrect(dx, dy, w, 6, 3, col_mix(offc, on, k)); xx += w + g; } } /* (right to left: the first choice on the right) */
      else { float tw2 = 96, x0 = rtl ? R : R - tw2, th = fmaxf(14, tw2 / n), k = r->dotP / (n - 1), tx = rtl ? x0 + (tw2 - th) * (1 - k) : x0 + (tw2 - th) * k;
        gfx_rrect(x0, dy + 1.5f, tw2, 3, 1.5f, offc); gfx_rrect(tx, dy + 0.5f, th, 5, 2.5f, on); } } /* (a long list: a short track, its place on it) */
    { /* a brief hint in front of the value: Audio's Original (what it does) */
      const char *hn = !strcmp(o->k, "defaultAudioTrack") && !strcmp(cur_val(o), "orig") ? T("Each film in its own language") : NULL;
      if (hn) { float used = text_width(o->raw ? o->lb : T(o->lb), 28, 600, -0.2f), room = CLW - 48 - rw - used - 32, hx = rtl ? vx + vw + 22 : vx - vw - 22;
      if (room > 120) { if (va < 1) gfx_opacity_push(va); line(hn, hx, vy, 34, 22, 500, col_mix(WHITE_A(150), col_alpha(ACC_FG, 0.8f), fk), 0, room, ar); if (va < 1) gfx_opacity_pop(); } } } /* (it comes and goes with the value) */
    }
}
static void draw(void) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; double now = app_now();
  /* the entrance: the pieces rise in once the screen is up (the panel itself stays) */
  float et = (float)(now - S.enterAt), fa = et < 0.42f ? ease_apply(EASE_CSS_EASE, et / 0.42f) : 1, fy = 22 * (1 - fa);
  /* ---- the categories ---- */
  float cx = MX(WX, CATW);
  gfx_offset_push(0, fy); gfx_clip_push(cx, WY, CATW, COLH); gfx_opacity_push(fa); gfx_offset_push(0, WY + S.catsY.v);
  hl_draw(&S.hc, cx, CATW, 0);
  for (int i = 0; i < ncat; i++) { const Cat *c = &cats[i];
    if (S.grpY[i] >= 0) { float d = et - stag(S.grpK[i]), e = d < 0.3f ? ease_apply(EASE_SNAP, d / 0.3f) : 1; if (e > 0.001f) { gfx_opacity_push(e);
      if (S.gap[i]) gfx_rect(cx + 20, S.grpY[i] + 10 * (1 - e), CATW - 40, 1, WHITE_A(26));
      else line(T(c->g), rtl ? cx + CATW - 20 : cx + 20, S.grpY[i] + 10 * (1 - e), 28, 22, 600, WHITE_A(158), 0, CATW - 40, al);
      gfx_opacity_pop(); } }
    float d = et - stag(S.catK[i]), e = d < 0.3f ? ease_apply(EASE_SNAP, d / 0.3f) : 1; if (e <= 0.001f) continue;
    int f = S.zone == 0 && i == S.cat, cur = i == S.cat && !f; float y = S.catY[i] + 10 * (1 - e), nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    if (S.zone != 2) hit_add(cx, S.catY[i], CATW, 64, cat_focus, NULL, i, 0);
    float cf = i < 32 ? catFk[i].v : f, cc2 = i < 32 ? catCk[i].v : cur; (void)cur; /* (eased: the colours turn as the highlight moves) */
    uint32_t tc = c->out ? col_mix(RGB(0xef, 0x8f, 0x8a), WHITE_A(255), cf) : col_mix(col_mix(WHITE_A(204), WHITE_A(255), cc2), ACC_FG, cf);
    uint32_t ic = c->out ? tc : col_mix(col_mix(WHITE_A(140), ACC3, cc2), ACC_FG, cf);
    gfx_opacity_push(e);
    icon_draw(c->ic, (rtl ? cx + CATW - 20 - 30 : cx + 20) + nx, y + 17 + ny, 30, ic);
    line(T(c->lb), (rtl ? cx + CATW - 70 : cx + 70) + nx, y + ny, 64, 27, 600, tc, -0.2f, CATW - 90 - (c->opts == supS && update_avail() ? 30 : 0), al);
    if (c->opts == supS && update_avail()) gfx_circle((rtl ? cx + 22 + 5 : cx + CATW - 22 - 5) + nx, y + 32 + ny, 5, f ? ACC_FG : ACC2); /* an update is waiting */
    gfx_opacity_pop(); }
  gfx_offset_pop(); gfx_opacity_pop(); gfx_clip_pop(); gfx_offset_pop();
  /* ---- the panel: see-through, the drifting light shows faintly ---- */
  float px = MX(PNX, PNW), clx = MX(CLX, CLW);
  float pnh = pnH.v > 1 ? pnH.v : COLH; /* (a tab whose page is one big picture: the panel hugs it) */
  gfx_rrect(px, WY, PNW, pnh, 24, RGBA(21, 19, 28, 150)); gfx_rrect_v(px, WY, PNW, pnh, 24, WHITE_A(10), WHITE_A(0)); gfx_ring(px, WY, PNW, pnh, 24, 1, WHITE_A(22)); /* glassy: the glows show a little through it */
  float oa = fa * S.loA.v * (1 - S.pkA.v), ox = -56 * S.pkX.v * (rtl ? -1 : 1);
  if (oa > 0.001f) { const Cat *c = &cats[S.shown]; int inZ = S.zone != 0 && S.cat == S.shown;
    /* the subtitles' preview stays in view (its heading too) while the rows under it scroll: what is set is seen as it changes */
    gfx_offset_push(ox, fy); gfx_clip_push(clx, CLY, CLW, CLH); gfx_opacity_push(oa);
    float ot = since(S.optsAt), oe = ot < 0.24f ? ease_apply(EASE_SNAP, ot / 0.24f) : 1; /* the settings come in from the side the focus moved to */
    gfx_offset_push(0, CLY + S.optsY.v);
    { float in = S.ho.in.v; hl_draw(&S.ho, app_rtl() ? clx : clx + in, CLW - in, 0); }
    if (oe < 1) { gfx_opacity_push(oe); gfx_offset_push(0, 14 * S.optsDir * (1 - oe)); }
    { line(T(c->lb), rtl ? clx + CLW - 24 : clx + 24, 0, HEADH, 38, 700, WHITE_A(255), -0.5f, CLW - 48, al);
      float y = HEADH + 18;
      if (c->prev && (!strcmp(c->prev, "pdemo") || !strcmp(c->prev, "hdemo"))) go_preview(c, clx, y, CLW, CLW * 9 / 16);
      else if (c->prev) { if (!strcmp(c->prev, "about")) preview_about(clx, y, CLW); else if (!strcmp(c->prev, "acct")) preview_acct(clx, y, CLW); else preview_look(clx, y, CLW, LOOK_H); } }
    float vis0 = -S.optsY.v - 120, vis1 = -S.optsY.v + CLH + 20;
    for (int i = 0; i < S.optN; i++) { if (S.optY[i] + S.optH[i] < vis0 || S.optY[i] > vis1) continue; /* only what can be seen */
      float ry = S.optY[i] + S.ra[i].dy.v; int f = inZ && i == S.idx && !wnBtn; /* (What's new holding the focus: no row drawn focused, its highlight hidden, so none drawn in its colours) */
      if (is_pcard(&c->opts[i])) { float cx0 = pc_x(clx, i); if (S.zone != 2 && S.cat == S.shown) hit_add(cx0, ry, pc_w(), S.optH[i], opt_focus, NULL, i, 0);
        draw_pcard(&c->opts[i], i, cx0, ry, pc_w(), S.optH[i], f, f && S.zone == 1 ? nudge_x(&S.nudge) : 0, f && S.zone == 1 ? nudge_y(&S.nudge) : 0); continue; }
      if (S.zone != 2 && S.cat == S.shown) hit_add(clx, ry, CLW, S.optH[i], opt_focus, NULL, i, 0);
      float nx = f && S.zone == 1 ? nudge_x(&S.nudge) : 0, ny = f && S.zone == 1 ? nudge_y(&S.nudge) : 0;
      draw_row(&c->opts[i], i, clx, ry, S.optH[i], f, nx, ny); }
    if (oe < 1) { gfx_offset_pop(); gfx_opacity_pop(); }
    gfx_offset_pop();
    edge_fades(clx, CLY, CLW, CLH, S.optsY.v < -0.5f, S.optTot + S.optsY.v > CLH + 2);
    gfx_opacity_pop(); gfx_clip_pop(); gfx_offset_pop(); }
  /* ---- the choices of one setting: drilled into, in the panel's place ---- */
  if (S.pkA.v > 0.001f && S.idx < cats[S.cat].n) { const Setting *o = &cats[S.cat].opts[S.idx]; float a = S.pkA.v, dx = 56 * (1 - S.pkX.v) * (rtl ? -1 : 1);
    float pkh = fminf(COLH, (PKY - WY) + o->nopts * 72.0f - 4 + 30); /* (the choices: as tall as they are, a long list scrolls) */
    if (S.zone == 2) { hit_act(0, 0, SB_W, SB_H, pick_outside, 0, 0); hit_shield(px, WY, PNW, pkh); }
    gfx_opacity_push(a * fa); gfx_offset_push(dx, 0);
    gfx_rrect(px, WY, PNW, pkh, 24, RGBA(21, 19, 28, 196));
    line(o->raw ? o->lb : T(o->lb), rtl ? clx + CLW - 24 : clx + 24, CLY, HEADH, 38, 700, WHITE_A(255), -0.5f, CLW - 48, al);
    gfx_clip_push(clx, PKY, CLW, PKH); gfx_offset_push(0, PKY + S.pickY.v);
    hl_draw(&S.hp, clx, CLW, 0);
    const char *cur = cur_val(o); float pt = since(S.pickAt);
    for (int j = 0; j < o->nopts; j++) { float y = j * 72.0f; if (y + 68 < -S.pickY.v - 10 || y > -S.pickY.v + PKH + 10) continue;
      float d = pt - stag(j + 2), e = d < 0.26f ? ease_apply(EASE_SNAP, d / 0.26f) : 1; if (e <= 0.001f) continue; /* each opening: they come in from the right, one after another */
      int f = j == S.pick, on = o->multi ? os_lang_has(cur, o->opts[j].v) : !strcmp(o->opts[j].v, cur); float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0, ex = 18 * (1 - e) * (rtl ? -1 : 1);
      if (S.zone == 2) hit_add(clx, y, CLW, 68, pick_focus, NULL, j, 0);
      gfx_opacity_push(e);
      const char *lb = !strcmp(o->k, "uiLang") ? o->opts[j].lb : T(o->opts[j].lb); char lbb[128]; if (!strcmp(o->k, "subsFontAr")) { snprintf(lbb, sizeof lbb, "%s  \xd9\x85\xd8\xb1\xd8\xad\xd8\xa8\xd8\xa7", lb); lb = lbb; } /* (an Arabic font: its sample beside its name) */
      line(lb, (rtl ? clx + CLW - 24 : clx + 24) + nx + ex, y + ny, 68, 28, font_wt(o, o->opts[j].v, on ? 600 : 400), f ? ACC_FG : on ? WHITE_A(255) : WHITE_A(209), 0, CLW - 48 - 40, al);
      if (on) icon_draw("check", (rtl ? clx + 24 + 2 : clx + CLW - 24 - 2 - 28) + nx + ex, y + 20 + ny, 28, f ? ACC_FG : ACC3);
      gfx_opacity_pop(); }
    gfx_offset_pop();
    edge_fades(clx, PKY, CLW, PKH, S.pickY.v < -0.5f, o->nopts * 72.0f - ROWGAP + 28 + S.pickY.v > PKH + 2);
    gfx_clip_pop(); gfx_offset_pop(); gfx_opacity_pop(); }
  /* ---- the key hints: each new set fades in ---- */
  { struct { int k, k2; const char *l; } ks[3]; int n = 0; /* the remote's keys, as everywhere */
    if (S.zone == 0) { ks[n].k = K_OK; ks[n].k2 = 0; ks[n++].l = cats[S.cat].out ? T("Log out") : T("Open"); /* (on Log out, OK signs out) */ ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Leave settings"); }
    else if (S.zone == 1 && best_speed_busy()) { ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Stop the test"); }
    else if (S.zone == 1 && S.idx < cats[S.cat].n && is_pcard(&cats[S.cat].opts[S.idx])) { ks[n].k = K_OK; ks[n].k2 = 0; ks[n++].l = T("Open"); ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Go to the categories"); } /* (a profile's card: OK opens its page) */
    else if (S.zone == 1 && S.idx < cats[S.cat].n && (!strcmp(cats[S.cat].opts[S.idx].k, "__homeEdit") || !strcmp(cats[S.cat].opts[S.idx].k, "__lookList"))) { ks[n].k = K_OK; ks[n].k2 = 0; ks[n++].l = T("Open"); ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Go to the categories"); } /* (Edit Home: OK opens it; the yellow key is told on the row itself) */
    else if (S.zone == 1) { ks[n].k = K_LEFT; ks[n].k2 = K_RIGHT; ks[n++].l = T("Change"); ks[n].k = K_OK; ks[n].k2 = 0; ks[n++].l = T("All choices"); ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Go to the categories"); }
    else { ks[n].k = K_OK; ks[n].k2 = 0; ks[n++].l = T("Confirm"); ks[n].k = K_BACK; ks[n].k2 = 0; ks[n++].l = T("Cancel"); }
    float kt = since(S.keysAt), ka = kt < 0.2f ? ease_apply(EASE_CSS_EASE, kt / 0.2f) : 1;
    gfx_opacity_push(fa * ka); gfx_offset_push(0, fy);
    float x = rtl ? SB_W - WX - 20 : WX + 20, cy = SB_H - 44 - 20;
    for (int i = 0; i < n; i++) { if (ks[i].k2) x += (rtl ? -1 : 1) * (key_hint(x, cy, ks[i].k, NULL, WHITE_A(220), rtl) + 8);
      x += (rtl ? -1 : 1) * (key_hint(x, cy, ks[i].k2 ? ks[i].k2 : ks[i].k, ks[i].l, WHITE_A(220), rtl) + 40); }
    gfx_offset_pop(); gfx_opacity_pop(); }
}
static void leave(void) { pstudio_demo_free(); homeedit_demo_free(); }
Screen setScreen = { enter, leave, key, tick, draw, NULL, NULL, NULL };
