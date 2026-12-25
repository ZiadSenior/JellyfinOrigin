#include "ui/osk.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include <stdio.h>
#include <string.h>

/* 5-row QWERTY keyboard: numbers, letters + URL essentials (:, ., /, -), and a sticky symbols layer.
   Row 4: Shift, Symbols (#+=), Space, Backspace, Done (832 px wide, 342 px tall). */
static const char *const ROWS[3][4] = {
  { "1234567890", "qwertyuiop", "asdfghjkl:", "zxcvbnm./-" }, /* 0: lower */
  { "1234567890", "QWERTYUIOP", "ASDFGHJKL:", "ZXCVBNM./-" }, /* 1: upper (auto-resets) */
  { "1234567890", "!@#$%^&*()", "_+=-{}[]|\\", ";:'\",.<>?~" }, /* 2: symbols (sticky) */
};
#define KW 76.0f
#define KH 62.0f
#define GAP 8.0f
#define COLS 10
static const float R4W[5] = { 116.0f, 116.0f, 280.0f, 128.0f, 160.0f }; /* sum + 4*8 = 832 px */
static int ncols(int r) { return r < 4 ? COLS : 5; }
static float key_w(int r, int c) { return r < 4 ? KW : R4W[c]; }
static float key_x(int r, int c) {
  if (r < 4) return c * (KW + GAP);
  float x = 0; for (int i = 0; i < c; i++) x += R4W[i] + GAP;
  return x;
}
static int nearest_col(int r, float cx) {
  int n = ncols(r), best = 0; float bestD = 1e9f;
  for (int i = 0; i < n; i++) {
    float d = cx - (key_x(r, i) + key_w(r, i) * 0.5f); if (d < 0) d = -d;
    if (d < bestD) { bestD = d; best = i; }
  }
  return best;
}
void osk_open(Osk *k) { k->open = 1; k->r = 1; k->c = 0; k->shift = 0; tween_to(&k->a, 1, 0.25f, EASE_OUT); k->shown = 0; }
void osk_close(Osk *k) { k->open = 0; tween_to(&k->a, 0, 0.2f, EASE_OUT); }
float osk_width(void) { return COLS * KW + (COLS - 1) * GAP; }
float osk_height(void) { return 5 * (KH + GAP) - GAP; }
int osk_key(Osk *k, int key, char *buf, size_t cap) {
  if (!k->open) return 0; int r0 = k->r, c0 = k->c;
  if (key == K_LEFT) { if (k->c > 0) k->c--; }
  else if (key == K_RIGHT) { if (k->c < ncols(k->r) - 1) k->c++; }
  else if (key == K_UP) {
    if (k->r > 0) { float cx = key_x(k->r, k->c) + key_w(k->r, k->c) * 0.5f; k->r--; k->c = nearest_col(k->r, cx); }
    else return 0;
  }
  else if (key == K_DOWN) {
    if (k->r < 4) { float cx = key_x(k->r, k->c) + key_w(k->r, k->c) * 0.5f; k->r++; k->c = nearest_col(k->r, cx); }
  }
  else if (key == K_OK) {
    size_t n = strlen(buf);
    int mode = (k->shift >= 0 && k->shift <= 2) ? k->shift : 0;
    if (k->r < 4) {
      char ch = ROWS[mode][k->r][k->c];
      if (n + 1 < cap) { buf[n] = ch; buf[n + 1] = 0; }
      if (mode == 1) k->shift = 0; /* Shift auto-returns to lowercase; Symbols stay active */
    }
    else if (k->c == 0) k->shift = (mode == 1) ? 0 : 1; /* Shift */
    else if (k->c == 1) k->shift = (mode == 2) ? 0 : 2; /* Symbols */
    else if (k->c == 2) { if (n + 1 < cap && n && buf[n - 1] != ' ') { buf[n] = ' '; buf[n + 1] = 0; } } /* Space */
    else if (k->c == 3) { if (n) { n--; while (n && (buf[n] & 0xc0) == 0x80) n--; buf[n] = 0; } } /* Backspace */
    else return 2; /* Done */
  }
  else if (key == K_BACK) { size_t n = strlen(buf); if (n) { n--; while (n && (buf[n] & 0xc0) == 0x80) n--; buf[n] = 0; } else return 2; }
  else return 0;
  if (key != K_OK && key != K_BACK && r0 == k->r && c0 == k->c) nudge_start(&k->nudge, key);
  return 1;
}
void osk_tick(Osk *k, float dt) { tween_tick(&k->a, dt); nudge_tick(&k->nudge, dt); tween_tick(&k->fx, dt); tween_tick(&k->fy, dt); tween_tick(&k->fw, dt); }
void osk_draw(Osk *k, float x, float y, float w) {
  float a = k->a.v; if (a <= 0.001f) return; (void)w;
  int mode = (k->shift >= 0 && k->shift <= 2) ? k->shift : 0;
  gfx_opacity_push(a); gfx_offset_push(0, 12 * (1 - a));
  float tx = x + key_x(k->r, k->c), ty = y + k->r * (KH + GAP), tw = key_w(k->r, k->c);
  if (!k->shown) { tween_set(&k->fx, tx); tween_set(&k->fy, ty); tween_set(&k->fw, tw); k->shown = 1; } else { tween_to(&k->fx, tx, 0.14f, EASE_OUT); tween_to(&k->fy, ty, 0.14f, EASE_OUT); tween_to(&k->fw, tw, 0.14f, EASE_OUT); }
  gfx_offset_push(nudge_x(&k->nudge), nudge_y(&k->nudge)); gfx_rrect(k->fx.v, k->fy.v, k->fw.v, KH, 14, ACC); gfx_offset_pop();
  for (int r = 0; r < 5; r++) for (int c = 0; c < ncols(r); c++) {
    float kx = x + key_x(r, c), ky = y + r * (KH + GAP), kw = key_w(r, c);
    int f = r == k->r && c == k->c;
    float nx = f ? nudge_x(&k->nudge) : 0, ny = f ? nudge_y(&k->nudge) : 0;
    int active = (r == 4 && c == 0 && mode == 1) || (r == 4 && c == 1 && mode == 2);
    if (!f) gfx_rrect(kx, ky, kw, KH, 14, WHITE_A(active ? 54 : 15));
    uint32_t fg = f ? ACC_FG : active ? WHITE_A(255) : WHITE_A(219);
    if (r < 4) { char s[2] = { ROWS[mode][r][c], 0 }; text_draw(s, kx + kw / 2 + nx, ky + (KH - text_line_height(26)) / 2 + ny, 26, 700, fg, 0, 0, ALIGN_CENTER); }
    else if (c == 0) text_draw(mode == 1 ? "ABC" : "Shift", kx + kw / 2 + nx, ky + (KH - text_line_height(22)) / 2 + ny, 22, 700, fg, 0.4f, 0, ALIGN_CENTER);
    else if (c == 1) text_draw(mode == 2 ? "abc" : "#+=", kx + kw / 2 + nx, ky + (KH - text_line_height(22)) / 2 + ny, 22, 700, fg, 0.4f, 0, ALIGN_CENTER);
    else if (c == 2) text_draw(T("Space"), kx + kw / 2 + nx, ky + (KH - text_line_height(22)) / 2 + ny, 22, 700, fg, 0.5f, 0, ALIGN_CENTER);
    else if (c == 3) icon_draw("backspace", kx + kw / 2 - 14 + nx, ky + KH / 2 - 14 + ny, 28, fg);
    else text_draw(T("Done"), kx + kw / 2 + nx, ky + (KH - text_line_height(22)) / 2 + ny, 22, 700, fg, 0.5f, 0, ALIGN_CENTER);
  }
  gfx_offset_pop(); gfx_opacity_pop();
}
