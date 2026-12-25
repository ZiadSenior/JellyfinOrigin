/* Watch Paths screen: franchise hero, viewing-order route switcher, and horizontal phase-grouped timeline. */
#include "screens/watchpath.h"
#include "core/app.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/watchpath.h"
#include "ui/gfx.h"
#include "ui/img.h"
#include "ui/sound.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MARGIN_X 64.0f
#define WP_CW 240.0f
#define WP_CH 360.0f
#define WP_CR 14.0f
#define WP_GAP 28.0f
#define WP_STEP (WP_CW + WP_GAP)
#define CARD_TOP 436.0f
#define PILL_Y 280.0f
#define PILL_H 48.0f
#define MAX_ROUTE_PILLS 8

static struct {
  char packId[48];
  int focusBand;     /* 0: route switcher pills, 1: timeline stops */
  int routeIdx;
  int routeCursor;
  int stopIdx;
  int ptrHold;
  Tween scrollX;
  Timer1 fade;
  Nudge nudge;
  unsigned lastVer;
  char bgUrl[512];
  float pillX[MAX_ROUTE_PILLS];
  float pillW[MAX_ROUTE_PILLS];
} WP;

static void route_stats(const WpPack *p, int rIdx, int *watchedOut, int *ownedOut, int *totalOut, int *firstNextOut) {
  int w = 0, o = 0, tot = 0, next = -1, firstOwned = -1;
  if (p && rIdx >= 0 && rIdx < p->nRoutes) {
    const WpRoute *rt = &p->routes[rIdx];
    tot = rt->nKeys;
    for (int i = 0; i < rt->nKeys; i++) {
      const WpMatch *mt = &p->matches[rt->nodeIdx[i]];
      if (mt->status != WP_MISSING) {
        o++;
        if (firstOwned < 0) firstOwned = i;
        if (mt->status == WP_WATCHED) w++;
        else if (next < 0) next = i;
      }
    }
  }
  if (watchedOut) *watchedOut = w;
  if (ownedOut) *ownedOut = o;
  if (totalOut) *totalOut = tot;
  if (firstNextOut) *firstNextOut = next >= 0 ? next : (firstOwned >= 0 ? firstOwned : 0);
}

static void sync_backdrop(const WpPack *p) {
  if (!p) return;
  const char *want = p->heroBackdrop;
  if (WP.routeIdx >= 0 && WP.routeIdx < p->nRoutes) {
    const WpRoute *rt = &p->routes[WP.routeIdx];
    if (WP.stopIdx >= 0 && WP.stopIdx < rt->nKeys) {
      const WpMatch *mt = &p->matches[rt->nodeIdx[WP.stopIdx]];
      if (mt->backdrop[0]) want = mt->backdrop;
      else if (mt->poster[0]) want = mt->poster;
    }
  }
  if ((!want || !want[0]) && p->heroPoster[0]) want = p->heroPoster;
  if (want && want[0] && strcmp(WP.bgUrl, want)) {
    snprintf(WP.bgUrl, sizeof WP.bgUrl, "%s", want);
    bg_set(WP.bgUrl, 120, p->heroPoster[0] ? p->heroPoster : NULL);
  }
}

static void scroll_to_stop(const WpPack *p, int instant) {
  if (!p || WP.routeIdx < 0 || WP.routeIdx >= p->nRoutes) return;
  int n = p->routes[WP.routeIdx].nKeys;
  if (n <= 0) { tween_set(&WP.scrollX, 0); return; }
  float avail = SB_W - 2.0f * MARGIN_X;
  float totalW = n * WP_CW + (n - 1) * WP_GAP;
  float maxScroll = totalW > avail ? totalW - avail : 0.0f;
  float center = WP.stopIdx * WP_STEP + WP_CW * 0.5f;
  float target = center - avail * 0.38f;
  if (target < 0.0f) target = 0.0f;
  if (target > maxScroll) target = maxScroll;
  if (instant) tween_set(&WP.scrollX, target);
  else tween_to(&WP.scrollX, target, 0.28f, EASE_ROW);
}

static void enter(const void *params) {
  const char *id = params ? (const char *)params : NULL;
  int fresh = id != NULL && *id != 0;
  if (fresh) snprintf(WP.packId, sizeof WP.packId, "%.*s", (int)(sizeof WP.packId - 1), id);

  const WpPack *p = wp_pack_get(WP.packId);
  WP.focusBand = 1;
  WP.ptrHold = 0;
  WP.bgUrl[0] = 0;
  WP.lastVer = wp_version();
  timer_start(&WP.fade, 0.35f);

  if (p) {
    if (fresh) {
      WP.routeIdx = wp_selected_route(p);
      WP.routeCursor = WP.routeIdx;
      int nextIdx = 0;
      route_stats(p, WP.routeIdx, NULL, NULL, NULL, &nextIdx);
      WP.stopIdx = nextIdx;
      scroll_to_stop(p, 1);
    } else {
      if (WP.routeIdx < 0 || WP.routeIdx >= p->nRoutes) WP.routeIdx = wp_selected_route(p);
      WP.routeCursor = WP.routeIdx;
      int n = p->routes[WP.routeIdx].nKeys;
      if (WP.stopIdx >= n) WP.stopIdx = n > 0 ? n - 1 : 0;
      scroll_to_stop(p, 1);
      wp_refresh_force();
    }
    wp_fetch_seasons(p->id);
    sync_backdrop(p);
  }
}

static void leave(void) { }

static void open_stop(const WpPack *p, int stopIdx) {
  if (!p || WP.routeIdx < 0 || WP.routeIdx >= p->nRoutes) return;
  const WpRoute *rt = &p->routes[WP.routeIdx];
  if (stopIdx < 0 || stopIdx >= rt->nKeys) return;
  int ni = rt->nodeIdx[stopIdx];
  const WpNode *nd = &p->nodes[ni];
  const WpMatch *mt = &p->matches[ni];
  if (mt->status == WP_MISSING || !mt->jfId[0]) {
    app_card_shake();
    toast(T("Not in your Jellyfin library"), 2200, NULL);
    return;
  }
  DetailParams dp;
  memset(&dp, 0, sizeof dp);
  snprintf(dp.it.id, sizeof dp.it.id, "%s", mt->jfId);
  snprintf(dp.it.type, sizeof dp.it.type, "%s", nd->isTv ? "series" : "movie");
  snprintf(dp.it.name, sizeof dp.it.name, "%s", nd->title);
  snprintf(dp.it.poster, sizeof dp.it.poster, "%s", mt->poster);
  snprintf(dp.it.background, sizeof dp.it.background, "%s", mt->backdrop);
  if (nd->year > 0) snprintf(dp.it.metaLine, sizeof dp.it.metaLine, "%d", nd->year);
  app_go(SCR_DETAIL, &dp, 0);
}

static void activate_route(const WpPack *p, int rIdx) {
  if (!p || rIdx < 0 || rIdx >= p->nRoutes) return;
  WP.routeIdx = rIdx;
  WP.routeCursor = rIdx;
  wp_select_route(p, rIdx);
  int nextIdx = 0;
  route_stats(p, rIdx, NULL, NULL, NULL, &nextIdx);
  WP.stopIdx = nextIdx;
  scroll_to_stop(p, 0);
  sync_backdrop(p);
  sound_play(SND_TOGGLE);
}

static int key(int k) {
  const WpPack *p = wp_pack_get(WP.packId);
  if (!p) { if (k == K_UP) topnav_focus(); return k != K_BACK; }
  WP.ptrHold = 0;

  if (k == K_BACK) return 0;

  if (WP.focusBand == 0) {
    if (k == K_LEFT) {
      if (WP.routeCursor > 0) { WP.routeCursor--; sound_focus(); }
      else nudge_start(&WP.nudge, k);
      return 1;
    }
    if (k == K_RIGHT) {
      if (WP.routeCursor + 1 < p->nRoutes) { WP.routeCursor++; sound_focus(); }
      else nudge_start(&WP.nudge, k);
      return 1;
    }
    if (k == K_UP) { topnav_focus(); return 1; }
    if (k == K_DOWN) { WP.focusBand = 1; sound_focus(); return 1; }
    if (k == K_OK) { activate_route(p, WP.routeCursor); WP.focusBand = 1; return 1; }
    return 1;
  }

  const WpRoute *rt = (WP.routeIdx >= 0 && WP.routeIdx < p->nRoutes) ? &p->routes[WP.routeIdx] : NULL;
  int n = rt ? rt->nKeys : 0;

  if (k == K_LEFT) {
    if (WP.stopIdx > 0) {
      WP.stopIdx--;
      scroll_to_stop(p, 0);
      sync_backdrop(p);
      sound_focus();
    } else {
      nudge_start(&WP.nudge, k);
    }
    return 1;
  }
  if (k == K_RIGHT) {
    if (WP.stopIdx + 1 < n) {
      WP.stopIdx++;
      scroll_to_stop(p, 0);
      sync_backdrop(p);
      sound_focus();
    } else {
      nudge_start(&WP.nudge, k);
    }
    return 1;
  }
  if (k == K_UP) {
    if (p->nRoutes > 0) {
      WP.focusBand = 0;
      WP.routeCursor = WP.routeIdx;
      sound_focus();
    } else {
      topnav_focus();
    }
    return 1;
  }
  if (k == K_DOWN) {
    nudge_start(&WP.nudge, k);
    return 1;
  }
  if (k == K_OK) {
    open_stop(p, WP.stopIdx);
    return 1;
  }
  return 1;
}

static void tick(float dt) {
  tween_tick(&WP.scrollX, dt);
  timer_tick(&WP.fade, dt);
  nudge_tick(&WP.nudge, dt);

  if (WP.lastVer != wp_version()) {
    WP.lastVer = wp_version();
    const WpPack *p = wp_pack_get(WP.packId);
    if (p) sync_backdrop(p);
  }
}

static int origin(float *x, float *y) {
  if (topNav.active || WP.focusBand != 1) return 0;
  float cx = MARGIN_X + WP.stopIdx * WP_STEP - WP.scrollX.v;
  if (app_rtl()) cx = SB_W - cx - WP_CW;
  *x = cx + WP_CW * 0.5f;
  *y = CARD_TOP + WP_CH * 0.5f;
  return 1;
}

static void on_pill_focus(int a, int b) {
  (void)b;
  topNav.active = 0;
  WP.focusBand = 0;
  WP.routeCursor = a;
}

static void on_pill_act(int a, int b) {
  (void)b;
  topNav.active = 0;
  const WpPack *p = wp_pack_get(WP.packId);
  if (p) { activate_route(p, a); WP.focusBand = 1; }
}

static void on_card_focus(int a, int b) {
  (void)b;
  topNav.active = 0;
  WP.ptrHold = 1;
  WP.focusBand = 1;
  if (WP.stopIdx != a) {
    WP.stopIdx = a;
    const WpPack *p = wp_pack_get(WP.packId);
    if (p) sync_backdrop(p);
  }
}

static void on_card_act(int a, int b) {
  (void)b;
  topNav.active = 0;
  WP.focusBand = 1;
  WP.stopIdx = a;
  const WpPack *p = wp_pack_get(WP.packId);
  if (p) open_stop(p, a);
}

static void draw_badge(float rightX, float y, const char *label, uint32_t bgCol, uint32_t fgCol) {
  float tw = text_width(label, 16, 700, 0.2f);
  float pw = tw + 20.0f;
  float ph = 28.0f;
  float x = rightX - pw;
  gfx_rrect(x, y, pw, ph, ph * 0.5f, bgCol);
  text_draw(label, x + 10.0f, y + (ph - text_line_height(16)) * 0.5f, 16, 700, fgCol, 0.2f, 0, ALIGN_LEFT);
}

static void draw_stop_card(const WpPack *p, const WpRoute *rt, int i, int nextIdx, float x, float y, int focused, int pass) {
  int ni = rt->nodeIdx[i];
  const WpNode *nd = &p->nodes[ni];
  const WpMatch *mt = &p->matches[ni];
  float drawX = x + (focused && mt->status == WP_MISSING ? app_card_shake_dx() : 0.0f);
  unsigned long long lk = lift_key(p, i);

  lift_begin(lk, pass, 0.0f, drawX, y, WP_CW, WP_CH, WP_CR);

  if (mt->status != WP_MISSING) {
    GLuint tex = mt->poster[0] ? img_get_shaped(mt->poster, (int)WP_CW, (int)WP_CH, WP_CR, 0) : 0;
    if (tex) {
      ph_box(drawX, y, WP_CW, WP_CH, WP_CR);
      ph_picture(tex, drawX, y, WP_CW, WP_CH, WP_CR, WHITE_A(255));
    } else if (mt->poster[0] && !img_shaped_failed(mt->poster, (int)WP_CW, (int)WP_CH, WP_CR, 0)) {
      ph_box(drawX, y, WP_CW, WP_CH, WP_CR);
    } else {
      Item tmp;
      memset(&tmp, 0, sizeof tmp);
      snprintf(tmp.name, sizeof tmp.name, "%s", nd->title);
      snprintf(tmp.background, sizeof tmp.background, "%s", mt->backdrop);
      card_standin(&tmp, drawX, y, WP_CW, WP_CH, WP_CR, 0, 0);
    }

    gfx_clip_push(drawX, y, WP_CW, WP_CH);
    gfx_rrect_v(drawX, y, WP_CW, 76, 0, BLACK_A(170), BLACK_A(0));
    if (mt->status == WP_IN_PROGRESS) {
      gfx_rrect_v(drawX, y + WP_CH - 54, WP_CW, 54, 0, BLACK_A(0), BLACK_A(210));
      float bw = WP_CW - 24.0f;
      float pr = mt->progress < 0.05f ? 0.05f : (mt->progress > 1.0f ? 1.0f : mt->progress);
      gfx_rrect(drawX + 12.0f, y + WP_CH - 16.0f, bw, 6.0f, 3.0f, WHITE_A(70));
      gfx_rrect(drawX + 12.0f, y + WP_CH - 16.0f, bw * pr, 6.0f, 3.0f, p->accent);
    }
    gfx_clip_pop();

    if (mt->status == WP_WATCHED) {
      draw_badge(drawX + WP_CW - 10.0f, y + 10.0f, T("Watched"), RGB(46, 204, 113), RGB(12, 16, 14));
    } else if (mt->status == WP_IN_PROGRESS) {
      draw_badge(drawX + WP_CW - 10.0f, y + 10.0f, T("In Progress"), p->accent, WHITE_A(255));
    } else if (i == nextIdx) {
      draw_badge(drawX + WP_CW - 10.0f, y + 10.0f, T("Up Next"), p->accent, WHITE_A(255));
    } else {
      draw_badge(drawX + WP_CW - 10.0f, y + 10.0f, T("In Library"), RGBA(14, 13, 20, 205), WHITE_A(235));
    }
  } else {
    gfx_rrect(drawX, y, WP_CW, WP_CH, WP_CR, RGBA(18, 17, 26, 224));
    gfx_clip_push(drawX, y, WP_CW, WP_CH);
    gfx_rect(drawX, y, WP_CW, 4.0f, col_alpha(p->accent, 0.72f));
    gfx_clip_pop();
    gfx_ring(drawX, y, WP_CW, WP_CH, WP_CR, 1.5f, focused ? WHITE_A(160) : WHITE_A(36));

    int lines = text_wrap_count(nd->title, WP_CW - 32.0f, 4, 21, 700, -0.2f);
    if (lines < 1) lines = 1;
    float lh = 26.0f;
    float ty = y + (WP_CH - 44.0f - lines * lh) * 0.5f;
    if (ty < y + 24.0f) ty = y + 24.0f;
    text_draw_wrapped(nd->title, drawX + WP_CW * 0.5f, ty, WP_CW - 32.0f, 4, 21, 700, WHITE_A(215), -0.2f, ALIGN_CENTER, lh);
    if (nd->year > 0) {
      char yr[16];
      snprintf(yr, sizeof yr, "%d", nd->year);
      text_draw(yr, drawX + WP_CW * 0.5f, ty + lines * lh + 8.0f, 18, 500, WHITE_A(135), 0.2f, 0, ALIGN_CENTER);
    }
    draw_badge(drawX + WP_CW - 12.0f, y + WP_CH - 40.0f, T("Not in library"), RGBA(255, 255, 255, 26), WHITE_A(185));
  }

  lift_end(lk, drawX, y, WP_CW, WP_CH, WP_CR);
}

static void draw(void) {
  const WpPack *p = wp_pack_get(WP.packId);
  if (!p) {
    text_draw(T("Watch Path not found."), MARGIN_X, 160, 32, 600, WHITE_A(200), 0, 0, ALIGN_LEFT);
    return;
  }

  float fa = WP.fade.on ? 1.0f - powf(1.0f - timer_x(&WP.fade), 2.0f) : 1.0f;
  gfx_opacity_push(fa);
  gfx_offset_push(nudge_x(&WP.nudge), nudge_y(&WP.nudge));

  /* Hero backdrop scrim */
  gfx_rrect_v(0, 0, SB_W, 440, 0, BLACK_A(170), BLACK_A(0));
  gfx_rrect_v(0, 440, SB_W, SB_H - 440, 0, BLACK_A(0), BLACK_A(215));

  /* Franchise title & accent bar */
  gfx_rrect(MARGIN_X, 118, 6, 48, 3, p->accent);
  text_draw(p->name, MARGIN_X + 20.0f, 112.0f, 46, 800, WHITE_A(255), -0.8f, SB_W - MARGIN_X * 2.0f - 20.0f, ALIGN_LEFT);

  int rIdx = (WP.routeIdx >= 0 && WP.routeIdx < p->nRoutes) ? WP.routeIdx : 0;
  const WpRoute *rt = &p->routes[rIdx];
  int watched = 0, owned = 0, total = 0, nextIdx = -1;
  route_stats(p, rIdx, &watched, &owned, &total, &nextIdx);

  char sub[160];
  snprintf(sub, sizeof sub, "%d / %d watched  ·  %d in library  ·  %s", watched, total, owned, rt->name);
  text_draw(sub, MARGIN_X + 20.0f, 172.0f, 24, 600, WHITE_A(210), 0.1f, SB_W - MARGIN_X * 2.0f - 20.0f, ALIGN_LEFT);

  if (rt->description[0]) {
    text_draw_wrapped(rt->description, MARGIN_X + 20.0f, 208.0f, 1180.0f, 2, 21, 400, WHITE_A(172), 0.0f, ALIGN_LEFT, 29.0f);
  }

  /* Route switcher pills */
  float px = MARGIN_X;
  for (int r = 0; r < p->nRoutes && r < MAX_ROUTE_PILLS; r++) {
    const WpRoute *cand = &p->routes[r];
    int active = (r == rIdx);
    int focused = (!topNav.active && WP.focusBand == 0 && WP.routeCursor == r);
    float tw = text_width(cand->name, 22, (active || focused) ? 700 : 500, 0.1f);
    float pw = tw + 40.0f;
    WP.pillX[r] = px;
    WP.pillW[r] = pw;

    uint32_t bg = focused ? col_alpha(p->accent, 0.55f) : active ? col_alpha(p->accent, 0.28f) : RGBA(18, 17, 26, 185);
    glass_rrect(px, PILL_Y, pw, PILL_H, PILL_H * 0.5f, bg, focused ? 0.18f : 0.08f, 0.0f, focused ? 0.55f : 0.14f);
    if (focused) gfx_ring(px, PILL_Y, pw, PILL_H, PILL_H * 0.5f, 2.5f, WHITE_A(240));
    else if (active) gfx_ring(px, PILL_Y, pw, PILL_H, PILL_H * 0.5f, 1.5f, col_alpha(p->accent, 0.9f));

    text_draw(cand->name, px + 20.0f, PILL_Y + (PILL_H - text_line_height(22)) * 0.5f, 22,
              (active || focused) ? 700 : 500, WHITE_A((active || focused) ? 255 : 195), 0.1f, 0, ALIGN_LEFT);
    hit_add(px, PILL_Y, pw, PILL_H, on_pill_focus, on_pill_act, r, 0);
    px += pw + 14.0f;
  }

  /* Timeline track */
  int rtl = app_rtl();
  gfx_clip_push(0.0f, 355.0f, SB_W, SB_H - 355.0f);

  /* Phase headers and stop numbers */
  const char *prevGroup = NULL;
  for (int i = 0; i < rt->nKeys; i++) {
    int ni = rt->nodeIdx[i];
    const WpNode *nd = &p->nodes[ni];
    float x = MARGIN_X + i * WP_STEP - WP.scrollX.v;
    if (rtl) x = SB_W - x - WP_CW;
    int newGroup = nd->group[0] && (!prevGroup || strcmp(prevGroup, nd->group) != 0);
    prevGroup = nd->group;
    if (x + WP_CW < -40.0f || x > SB_W + 40.0f) continue;

    if (newGroup) {
      gfx_circle(x + 6.0f, 384.0f, 5.0f, p->accent);
      text_draw(nd->group, x + 18.0f, 372.0f, 20, 700, WHITE_A(225), 0.2f, WP_CW * 1.8f, ALIGN_LEFT);
    }

    char idxLbl[16];
    snprintf(idxLbl, sizeof idxLbl, "#%d", i + 1);
    int focused = (!topNav.active && WP.focusBand == 1 && WP.stopIdx == i);
    text_draw(idxLbl, x + 4.0f, 405.0f, 18, 700, focused ? p->accent : WHITE_A(135), 0.2f, 0, ALIGN_LEFT);
  }

  /* Timeline cards in two passes (unfocused first, focused on top) */
  int fi = (!topNav.active && WP.focusBand == 1 && WP.stopIdx >= 0 && WP.stopIdx < rt->nKeys) ? WP.stopIdx : -1;
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < rt->nKeys; i++) {
      int focused = (i == fi);
      if (focused != pass) continue;
      float x = MARGIN_X + i * WP_STEP - WP.scrollX.v;
      if (rtl) x = SB_W - x - WP_CW;
      if (x + WP_CW < -60.0f || x > SB_W + 60.0f) continue;

      draw_stop_card(p, rt, i, nextIdx, x, CARD_TOP, focused, pass);

      int ni = rt->nodeIdx[i];
      const WpNode *nd = &p->nodes[ni];
      const WpMatch *mt = &p->matches[ni];
      float capY = CARD_TOP + WP_CH + (focused ? 24.0f : 14.0f);
      text_draw_wrapped(nd->title, x, capY, WP_CW, 2, 20, focused ? 700 : 500,
                        WHITE_A(focused ? 255 : 210), -0.1f, ALIGN_LEFT, 25.0f);
      char meta[96] = "";
      if (nd->isTv && mt->ownedEps > 0) snprintf(meta, sizeof meta, "%d · %d/%d eps", nd->year, mt->watchedEps, mt->ownedEps);
      else if (nd->isTv && nd->year > 0) snprintf(meta, sizeof meta, "%d · TV", nd->year);
      else if (nd->year > 0) snprintf(meta, sizeof meta, "%d", nd->year);
      if (meta[0]) {
        text_draw(meta, x, capY + 54.0f, 18, 500, WHITE_A(focused ? 185 : 145), 0.1f, WP_CW, ALIGN_LEFT);
      }
      hit_add(x, CARD_TOP, WP_CW, WP_CH, on_card_focus, on_card_act, i, 0);
    }
  }

  gfx_clip_pop();

  /* Footer hint bar */
  float hx = MARGIN_X;
  hx += key_hint(hx, SB_H - 36.0f, K_OK, T(WP.focusBand == 0 ? "Switch route" : "Open"), WHITE_A(165), 0) + 28.0f;
  key_hint(hx, SB_H - 36.0f, K_BACK, T("Back"), WHITE_A(165), 0);

  gfx_offset_pop();
  gfx_opacity_pop();
}

Screen wpScreen = { enter, leave, key, tick, draw, NULL, NULL, NULL, origin, NULL };
