/* Jellyfin REST API backend implementing the stremio.h + jellyfin.h interfaces. */
#include "platform/plat.h"
#include "core/jellyfin.h"
#include "core/stremio.h"
#include "core/update.h"
#include "core/notify.h"
#include "core/forcedsubs.h"
#include "core/net.h"
#include "core/store.h"
#include "core/profiles.h"
#include "core/profsync.h"
#include "core/json.h"
#include "core/i18n.h"
#include "core/addons.h"
#include "screens/board.h"
#include "screens/player.h"
#include "ui/face.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <SDL2/SDL.h>

static unsigned libVer = 1;
static Uint32 libSyncT;
static int libSyncing;
static int sessGone;
static int addAdded, addRemoved;

/* ---- small helpers ------------------------------------------------------------------------ */
static void copy_str(char *dst, size_t cap, const char *s) {
  if (!cap) return;
  if (!s) { dst[0] = 0; return; }
  size_t n = strlen(s);
  if (n >= cap) n = cap - 1;
  memmove(dst, s, n);
  dst[n] = 0;
}

static void urlenc(const char *s, char *out, size_t cap) {
  size_t o = 0;
  static const char *hex = "0123456789ABCDEF";
  if (!s) { if (cap) out[0] = 0; return; }
  for (; *s && o + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out[o++] = (char)c;
    } else {
      out[o++] = '%';
      out[o++] = hex[c >> 4];
      out[o++] = hex[c & 15];
    }
  }
  out[o] = 0;
}

static void now_iso(char *out, size_t cap) {
  time_t t = time(NULL);
  struct tm tm;
  gmtime_r(&t, &tm);
  strftime(out, cap, "%Y-%m-%dT%H:%M:%S.000Z", &tm);
}

static double tms(const cJSON *v) {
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

static void set_str(cJSON *o, const char *k, const char *v) {
  cJSON *n = cJSON_CreateString(v ? v : "");
  if (!n) return;
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddItemToObject(o, k, n);
}

static void set_bool(cJSON *o, const char *k, int v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddBoolToObject(o, k, v);
}

static void set_num(cJSON *o, const char *k, double v) {
  cJSON_DeleteItemFromObjectCaseSensitive(o, k);
  cJSON_AddNumberToObject(o, k, v);
}

int sb_is_imdb(const char *id) {
  return id && id[0] == 't' && id[1] == 't' && id[2] >= '0' && id[2] <= '9';
}

/* ---- Jellyfin auth & server helpers ------------------------------------------------------- */
const char *jf_server_url(void) {
  return store_get("jfServer", "");
}

void jf_normalize_server(const char *in, char *out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!in) return;
  while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
  size_t n = strlen(in);
  while (n > 0 && (in[n - 1] == ' ' || in[n - 1] == '\t' || in[n - 1] == '\r' || in[n - 1] == '\n' || in[n - 1] == '/'))
    n--;
  if (!n) return;
  if (!strncasecmp(in, "http://", 7) || !strncasecmp(in, "https://", 8)) {
    if (n >= cap) n = cap - 1;
    memcpy(out, in, n);
    out[n] = 0;
  } else {
    snprintf(out, cap, "http://%.*s", (int)n, in);
  }
}

const char *jf_device_id(void) {
  static char cached[64];
  const char *d = store_get("jfDeviceId", NULL);
  if (d && *d) {
    copy_str(cached, sizeof cached, d);
    return cached;
  }
  unsigned int r1 = (unsigned int)time(NULL) ^ (unsigned int)SDL_GetTicks();
  unsigned int r2 = (unsigned int)rand() ^ (unsigned int)(uintptr_t)&cached;
  snprintf(cached, sizeof cached, "jfwo-%08x%08x", r1, r2);
  store_set("jfDeviceId", cached);
  store_flush();
  return cached;
}

static void jf_auth_header_with_token(char *out, size_t cap, const char *tok) {
  const char *dev = jf_device_id();
  const char *ver = update_current();
  if (!ver || !*ver) ver = "0.5.0";
  if (tok && *tok) {
    snprintf(out, cap,
             "Authorization: MediaBrowser Client=\"Prism\", Device=\"LG webOS TV\", "
             "DeviceId=\"%s\", Version=\"%s\", Token=\"%s\"",
             dev, ver, tok);
  } else {
    snprintf(out, cap,
             "Authorization: MediaBrowser Client=\"Prism\", Device=\"LG webOS TV\", "
             "DeviceId=\"%s\", Version=\"%s\"",
             dev, ver);
  }
}

void jf_auth_header(char *out, size_t cap) {
  jf_auth_header_with_token(out, cap, sb_auth_key());
}

static void jf_image_url(const char *server, const char *itemId, const char *kind,
                         const char *params, char *out, size_t cap) {
  if (!server || !*server || !itemId || !*itemId) {
    if (cap) out[0] = 0;
    return;
  }
  if (params && *params)
    snprintf(out, cap, "%s/Items/%s/Images/%s?%s", server, itemId, kind, params);
  else
    snprintf(out, cap, "%s/Items/%s/Images/%s", server, itemId, kind);
}

/* ---- account ------------------------------------------------------------------------------ */
int sb_init(void) { return 1; }
const char *sb_auth_key(void) { return store_get("authKey", NULL); }
int sb_signed_in(void) {
  const char *k = sb_auth_key();
  const char *s = jf_server_url();
  return k && *k && s && *s;
}

int sb_session_check(const cJSON *j) {
  (void)j;
  return 0;
}

int sb_session_gone_take(void) {
  int g = sessGone;
  sessGone = 0;
  return g;
}

const char *sb_user_email(void) {
  const char *n = store_get("jfUserName", NULL);
  if (n && *n) return n;
  return js_str(store_node("user"), "email", "");
}

const char *sb_user_id(void) {
  const char *u = store_get("jfUserId", NULL);
  if (u && *u) return u;
  return js_str(store_node("user"), "_id", "");
}

typedef struct { SbCb cb; void *ud; char server[256]; int addUser; } LoginBox;

void jf_account_save(const char *profId, const char *server, const char *token, const char *uid, const char *uname) {
  if (!profId || !*profId) return;
  cJSON *acc = store_root_node("jfAccounts");
  if (!cJSON_IsObject(acc)) {
    acc = cJSON_CreateObject();
    store_root_set_node("jfAccounts", acc);
  }
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "server", server ? server : "");
  cJSON_AddStringToObject(e, "token", token ? token : "");
  cJSON_AddStringToObject(e, "userId", uid ? uid : "");
  cJSON_AddStringToObject(e, "userName", uname ? uname : "");
  cJSON_DeleteItemFromObjectCaseSensitive(acc, profId);
  cJSON_AddItemToObject(acc, profId, e);
  store_root_set_node("jfAccounts", acc);
  store_flush();
}

void jf_account_delete(const char *profId) {
  if (!profId || !*profId || !strcmp(profId, PROF_MAIN)) return;
  cJSON *acc = store_root_node("jfAccounts");
  if (!cJSON_IsObject(acc)) return;
  cJSON_DeleteItemFromObjectCaseSensitive(acc, profId);
  store_root_set_node("jfAccounts", acc);
  store_flush();
}

void jf_account_apply_active(void) {
  cJSON *acc = store_root_node("jfAccounts");
  if (!cJSON_IsObject(acc)) {
    const char *srv = store_root_get("jfServer", "");
    const char *tok = store_root_get("jfToken", store_root_get("authKey", ""));
    const char *uid = store_root_get("jfUserId", "");
    const char *unm = store_root_get("jfUserName", "");
    if (srv[0] && tok[0] && uid[0]) {
      jf_account_save(PROF_MAIN, srv, tok, uid, unm);
      acc = store_root_node("jfAccounts");
    }
  }
  if (!cJSON_IsObject(acc)) return;

  const char *act = profiles_active();
  const cJSON *e = cJSON_GetObjectItemCaseSensitive(acc, act);
  if (!cJSON_IsObject(e)) e = cJSON_GetObjectItemCaseSensitive(acc, PROF_MAIN);
  if (!cJSON_IsObject(e)) return;

  const char *srv = js_str(e, "server", "");
  const char *tok = js_str(e, "token", "");
  const char *uid = js_str(e, "userId", "");
  const char *unm = js_str(e, "userName", "");
  if (!srv[0] || !tok[0] || !uid[0]) return;

  store_root_set("jfServer", srv);
  store_root_set("jfToken", tok);
  store_root_set("authKey", tok);
  store_root_set("jfUserId", uid);
  store_root_set("jfUserName", unm);
  cJSON *uo = cJSON_CreateObject();
  cJSON_AddStringToObject(uo, "_id", uid);
  cJSON_AddStringToObject(uo, "email", unm);
  store_root_set_node("user", uo);
}

int jf_user_avatar_url(const char *profId, char *out, size_t cap) {
  if (!cap) return 0;
  out[0] = 0;
  const char *srv = NULL, *uid = NULL, *tok = NULL;
  cJSON *acc = store_root_node("jfAccounts");
  if (cJSON_IsObject(acc) && profId && *profId) {
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(acc, profId);
    if (cJSON_IsObject(e)) {
      srv = js_str(e, "server", "");
      uid = js_str(e, "userId", "");
      tok = js_str(e, "token", "");
    }
  }
  if ((!srv || !*srv || !uid || !*uid) && (!profId || !*profId || !strcmp(profId, profiles_active()))) {
    srv = jf_server_url();
    uid = sb_user_id();
    tok = sb_auth_key();
  }
  if (!srv || !*srv || !uid || !*uid) return 0;
  if (tok && *tok)
    snprintf(out, cap, "%s/Users/%s/Images/Primary?maxWidth=256&quality=90&api_key=%s", srv, uid, tok);
  else
    snprintf(out, cap, "%s/Users/%s/Images/Primary?maxWidth=256&quality=90", srv, uid);
  return 1;
}

static const char *find_existing_prof_for(const char *server, const char *uid) {
  cJSON *acc = store_root_node("jfAccounts");
  if (!cJSON_IsObject(acc) || !server || !uid) return NULL;
  int n = profiles_count();
  for (int i = 0; i < n; i++) {
    const Profile *p = profiles_at(i);
    if (!p) continue;
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(acc, p->id);
    if (cJSON_IsObject(e) && !strcmp(js_str(e, "server", ""), server) && !strcmp(js_str(e, "userId", ""), uid))
      return p->id;
  }
  return NULL;
}

static void on_jf_auth(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  LoginBox *x = ud;
  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  const char *tok = js_str(j, "AccessToken", NULL);
  const cJSON *u = js_obj(j, "User");
  const char *uid = js_str(u, "Id", "");
  const char *uname = js_str(u, "Name", "");
  if (tok && *tok && *uid) {
    if (x->addUser) {
      const char *existing = find_existing_prof_for(x->server, uid);
      if (existing) {
        jf_account_save(existing, x->server, tok, uid, uname);
        if (strcmp(profiles_active(), existing)) profiles_use(existing);
        else jf_account_apply_active();
      } else {
        unsigned seed = face_starters[0];
        int pal = 0;
        for (int s = 0; s < FACE_STARTERS; s++) {
          int used = 0;
          for (int i = 0; i < profiles_count(); i++) {
            if (face_kind(profiles_at(i)->seed) == (int)face_starters[s]) { used = 1; break; }
          }
          if (!used) { seed = face_starters[s]; break; }
        }
        for (int c = 0; c < FACE_PALETTES; c++) {
          int pc = (c * 7) % FACE_PALETTES, used = 0;
          for (int i = 0; i < profiles_count(); i++) {
            if (profiles_at(i)->pal == pc) { used = 1; break; }
          }
          if (!used) { pal = pc; break; }
        }
        char shortName[64];
        profiles_short(uname[0] ? uname : "User", shortName, sizeof shortName);
        if (!shortName[0]) snprintf(shortName, sizeof shortName, "User");
        char newId[12] = "";
        if (!profiles_add(shortName, seed, pal, newId, sizeof newId)) {
          net_json_free(j);
          x->cb(0, T("Could not add user (limit reached)"), x->ud);
          free(x);
          return;
        }
        jf_account_save(newId, x->server, tok, uid, uname);
        profiles_use(newId);
      }
      store_flush();
      x->cb(1, NULL, x->ud);
    } else {
      store_root_set("jfServer", x->server);
      store_root_set("jfToken", tok);
      store_root_set("authKey", tok);
      store_root_set("jfUserId", uid);
      store_root_set("jfUserName", uname);
      cJSON *uo = cJSON_CreateObject();
      cJSON_AddStringToObject(uo, "_id", uid);
      cJSON_AddStringToObject(uo, "email", uname);
      store_root_set_node("user", uo);
      profiles_account_enter("jellyfin");
      jf_account_save(PROF_MAIN, x->server, tok, uid, uname);
      char shortName[64];
      profiles_short(uname[0] ? uname : "User", shortName, sizeof shortName);
      if (shortName[0]) profiles_rename(PROF_MAIN, shortName);
      store_flush();
      x->cb(1, NULL, x->ud);
    }
  } else {
    char msg[160];
    if (st == 401 || st == 400) snprintf(msg, sizeof msg, "%s", T("Invalid username or password"));
    else if (st == 0) snprintf(msg, sizeof msg, "%s", T("Could not reach Jellyfin server"));
    else snprintf(msg, sizeof msg, "HTTP %d", st);
    x->cb(0, msg, x->ud);
  }
  net_json_free(j);
  free(x);
}

static void jf_login_ex(const char *server, const char *username, const char *password, int addUser, SbCb cb, void *ud) {
  char norm[256];
  jf_normalize_server(server, norm, sizeof norm);
  if (!norm[0]) { cb(0, T("Enter server URL"), ud); return; }

  char url[320], hdr[512];
  snprintf(url, sizeof url, "%s/Users/AuthenticateByName", norm);
  jf_auth_header_with_token(hdr, sizeof hdr, NULL);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "Username", username ? username : "");
  cJSON_AddStringToObject(o, "Pw", password ? password : "");
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);

  LoginBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  x->addUser = addUser;
  copy_str(x->server, sizeof x->server, norm);
  net_post_hdr_t(url, body, "application/json", hdr, 15000, on_jf_auth, x);
  free(body);
}

void jf_login(const char *server, const char *username, const char *password, SbCb cb, void *ud) {
  jf_login_ex(server, username, password, 0, cb, ud);
}

void jf_login_for_add(const char *server, const char *username, const char *password, SbCb cb, void *ud) {
  jf_login_ex(server, username, password, 1, cb, ud);
}

void sb_login(const char *email, const char *password, SbCb cb, void *ud) {
  jf_login(jf_server_url(), email, password, cb, ud);
}

void sb_finish_login(const char *ak, SbCb cb, void *ud) {
  if (ak && *ak) store_set("authKey", ak);
  if (cb) cb(1, NULL, ud);
}

/* Quick Connect */
typedef struct { JfQcInitCb cb; void *ud; } QcInitBox;
static void on_qc_init(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  QcInitBox *x = ud;
  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  const char *code = js_str(j, "Code", NULL);
  const char *secret = js_str(j, "Secret", NULL);
  if (code && *code && secret && *secret) {
    x->cb(1, code, secret, NULL, x->ud);
  } else {
    const char *err = (st == 401 || st == 403 || st == 404) ? T("Quick Connect disabled on server")
                      : st == 0 ? T("Server unreachable") : T("Quick Connect unavailable");
    x->cb(0, NULL, NULL, err, x->ud);
  }
  net_json_free(j);
  free(x);
}

unsigned jf_qc_initiate(const char *server, JfQcInitCb cb, void *ud) {
  char norm[256];
  jf_normalize_server(server, norm, sizeof norm);
  if (!norm[0]) { cb(0, NULL, NULL, T("Enter server URL"), ud); return 0; }
  char url[320], hdr[512];
  snprintf(url, sizeof url, "%s/QuickConnect/Initiate", norm);
  jf_auth_header_with_token(hdr, sizeof hdr, NULL);
  QcInitBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  return net_post_hdr_t(url, "", "application/json", hdr, 10000, on_qc_init, x);
}

typedef struct { JfQcPollCb cb; void *ud; } QcPollBox;
static void on_qc_poll(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  QcPollBox *x = ud;
  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  int auth = j ? js_bool(j, "Authenticated", 0) : 0;
  x->cb(j != NULL, auth, x->ud);
  net_json_free(j);
  free(x);
}

unsigned jf_qc_poll(const char *server, const char *secret, JfQcPollCb cb, void *ud) {
  char norm[256], enc[256], url[600], hdr[512];
  jf_normalize_server(server, norm, sizeof norm);
  if (!norm[0] || !secret || !*secret) { cb(0, 0, ud); return 0; }
  urlenc(secret, enc, sizeof enc);
  snprintf(url, sizeof url, "%s/QuickConnect/Connect?secret=%s", norm, enc);
  jf_auth_header_with_token(hdr, sizeof hdr, NULL);
  QcPollBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  return net_get_hdr(url, hdr, on_qc_poll, x);
}

static void jf_qc_auth_ex(const char *server, const char *secret, int addUser, SbCb cb, void *ud) {
  char norm[256];
  jf_normalize_server(server, norm, sizeof norm);
  if (!norm[0] || !secret || !*secret) { cb(0, T("Quick Connect failed"), ud); return; }
  char url[320], hdr[512];
  snprintf(url, sizeof url, "%s/Users/AuthenticateWithQuickConnect", norm);
  jf_auth_header_with_token(hdr, sizeof hdr, NULL);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "Secret", secret);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  LoginBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  x->addUser = addUser;
  copy_str(x->server, sizeof x->server, norm);
  net_post_hdr_t(url, body, "application/json", hdr, 15000, on_jf_auth, x);
  free(body);
}

void jf_qc_authenticate(const char *server, const char *secret, SbCb cb, void *ud) {
  jf_qc_auth_ex(server, secret, 0, cb, ud);
}

void jf_qc_auth_for_add(const char *server, const char *secret, SbCb cb, void *ud) {
  jf_qc_auth_ex(server, secret, 1, cb, ud);
}

static void meta_clear_all(void);

void sb_logout(void) {
  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();
  if (srv[0] && tok && *tok) {
    char url[320], hdr[512];
    snprintf(url, sizeof url, "%s/Sessions/Logout", srv);
    jf_auth_header(hdr, sizeof hdr);
    net_post_hdr_t(url, "", "application/json", hdr, 5000, NULL, NULL);
  }
  sb_forget_local();
}

void sb_forget_local(void) {
  profiles_account_leave();
  store_remove("notifs");
  store_root_remove("authKey");
  store_root_remove("jfToken");
  store_root_remove("jfUserId");
  store_root_remove("jfUserName");
  store_root_remove("user");
  store_root_remove("jfAccounts");
  store_remove("addons");
  store_remove("jfViews");
  store_remove("jfGenres");
  store_remove("lib");
  store_remove("streams");
  store_flush();
  meta_clear_all();
  lib_invalidate();
}

/* ---- views / genres ("addons" compatibility) ---------------------------------------------- */
cJSON *sb_addons(void) { return NULL; }
int sb_addon_on(const cJSON *a) { (void)a; return 1; }
unsigned sb_addons_sig(void) {
  unsigned h = 2166136261u;
  const cJSON *v = store_node("jfViews"), *it;
  if (cJSON_IsArray(v)) {
    cJSON_ArrayForEach(it, v) {
      for (const char *p = js_str(it, "id", ""); *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
      h = (h ^ ',') * 16777619u;
    }
  }
  return h;
}
void sb_addon_key(const cJSON *a, char *out, size_t cap) {
  (void)a;
  copy_str(out, cap, "jellyfin");
}
void sb_addon_sync_counts(int *added, int *removed) {
  if (added) *added = addAdded;
  if (removed) *removed = addRemoved;
}

typedef struct { void (*cb)(int, void *); void *ud; } ViewsBox;

static void on_jf_genres(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; (void)ud;
  if (st >= 200 && st < 300) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items"), *it;
    if (items) {
      cJSON *arr = cJSON_CreateArray();
      cJSON_ArrayForEach(it, items) {
        const char *nm = js_str(it, "Name", "");
        if (*nm) cJSON_AddItemToArray(arr, cJSON_CreateString(nm));
      }
      store_set_node("jfGenres", arr);
    }
    net_json_free(j);
  }
}

static void on_jf_views(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  ViewsBox *x = ud;
  int changed = 0;
  if (st >= 200 && st < 300) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items"), *it;
    if (items) {
      cJSON *arr = cJSON_CreateArray();
      cJSON_ArrayForEach(it, items) {
        const char *id = js_str(it, "Id", "");
        const char *nm = js_str(it, "Name", "");
        const char *ct = js_str(it, "CollectionType", "");
        if (!*id || !*nm) continue;
        if (!strcmp(ct, "music") || !strcmp(ct, "books") || !strcmp(ct, "photos") ||
            !strcmp(ct, "playlists") || !strcmp(ct, "livetv") || !strcmp(ct, "folders"))
          continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "id", id);
        cJSON_AddStringToObject(o, "name", nm);
        cJSON_AddStringToObject(o, "ctype", ct);
        cJSON_AddItemToArray(arr, o);
      }
      char *newStr = cJSON_PrintUnformatted(arr);
      const cJSON *old = store_node("jfViews");
      char *oldStr = old ? cJSON_PrintUnformatted(old) : NULL;
      if (!oldStr || strcmp(oldStr, newStr)) changed = 1;
      free(oldStr);
      free(newStr);
      addAdded = cJSON_GetArraySize(arr);
      addRemoved = 0;
      store_set_node("jfViews", arr);
      store_flush();
    }
    net_json_free(j);
  }
  if (x->cb) x->cb(changed, x->ud);
  free(x);
}

void sb_sync_addons(void (*cb)(int changed, void *ud), void *ud) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !sb_auth_key()) {
    if (cb) cb(0, ud);
    return;
  }
  char hdr[512], url[512];
  jf_auth_header(hdr, sizeof hdr);

  snprintf(url, sizeof url, "%s/Users/%s/Views", srv, uid);
  ViewsBox *x = calloc(1, sizeof *x);
  x->cb = cb;
  x->ud = ud;
  net_get_hdr(url, hdr, on_jf_views, x);

  snprintf(url, sizeof url, "%s/Genres?UserId=%s", srv, uid);
  net_get_hdr(url, hdr, on_jf_genres, NULL);
}

/* ---- Home, Discover & Search catalog definitions ------------------------------------------ */
static void make_def(CatalogDef *d, const char *title, const char *type, const char *url,
                     const char *key, int skip) {
  memset(d, 0, sizeof *d);
  copy_str(d->title, sizeof d->title, title);
  copy_str(d->type, sizeof d->type, type);
  copy_str(d->url, sizeof d->url, url);
  copy_str(d->path, sizeof d->path, url);
  copy_str(d->key, sizeof d->key, key);
  copy_str(d->okey, sizeof d->okey, key);
  d->skip = skip;
}

int sb_home_defs(CatalogDef *out, int max) {
  int n = 0;
  if (n < max) {
    make_def(&out[n++], "Next Up", "series", "jf://nextup", "jf_nextup", 0);
  }
  const cJSON *views = store_node("jfViews"), *v;
  if (cJSON_IsArray(views)) {
    cJSON_ArrayForEach(v, views) {
      if (n >= max) break;
      const char *id = js_str(v, "id", "");
      const char *nm = js_str(v, "name", "");
      const char *ct = js_str(v, "ctype", "");
      if (!*id || !*nm) continue;
      char title[96], url[256], key[48];
      snprintf(key, sizeof key, "jf_lat_%.32s", id);
      if (!strcmp(ct, "boxsets")) {
        snprintf(title, sizeof title, "%s", nm);
        snprintf(url, sizeof url, "jf://items/%s?type=boxsets", id);
        make_def(&out[n++], title, "movie", url, key, 0);
      } else {
        const char *type = !strcmp(ct, "tvshows") ? "series"
                         : !strcmp(ct, "movies") ? "movie"
                         : "all";
        snprintf(title, sizeof title, "Latest %s", nm);
        snprintf(url, sizeof url, "jf://latest/%s?type=%s", id, type);
        make_def(&out[n++], title, !strcmp(type, "series") ? "series" : "movie", url, key, 0);
      }
    }
  }
  if (n < max) make_def(&out[n++], "Favorites", "movie", "jf://favorites", "jf_opt_favorites", 0);
  if (n < max) make_def(&out[n++], "Recently Watched", "movie", "jf://watched", "jf_opt_watched", 0);
  if (n < max) make_def(&out[n++], "Top Rated Movies", "movie", "jf://toprated?type=movie", "jf_opt_top_movies", 0);
  if (n < max) make_def(&out[n++], "Top Rated Series", "series", "jf://toprated?type=series", "jf_opt_top_series", 0);
  return n;
}

int sb_disc_types(char (*out)[16], int max) {
  int n = 0;
  if (n < max) copy_str(out[n++], 16, "movie");
  if (n < max) copy_str(out[n++], 16, "series");
  return n;
}

int sb_disc_cats(const char *type, CatalogDef *out, char (*addon)[64], int max) {
  int n = 0;
  const cJSON *views = store_node("jfViews"), *v;
  if (cJSON_IsArray(views)) {
    cJSON_ArrayForEach(v, views) {
      if (n >= max) break;
      const char *id = js_str(v, "id", "");
      const char *nm = js_str(v, "name", "");
      const char *ct = js_str(v, "ctype", "");
      if (!*id || !*nm) continue;
      int wantMovie = !type || !*type || !strcmp(type, "movie");
      int wantSeries = !type || !*type || !strcmp(type, "series");
      if (!strcmp(ct, "tvshows") && !wantSeries) continue;
      if (!strcmp(ct, "movies") && !wantMovie) continue;
      const char *dtype = !strcmp(ct, "tvshows") ? "series"
                        : !strcmp(ct, "movies") ? "movie"
                        : (type && *type ? type : "movie");
      const char *qtype = !strcmp(ct, "boxsets") ? "boxsets"
                        : !strcmp(ct, "homevideos") ? "homevideos"
                        : !strcmp(ct, "musicvideos") ? "musicvideos"
                        : !strcmp(ct, "tvshows") ? "series"
                        : !strcmp(ct, "movies") ? "movie"
                        : "all";
      char url[256], key[48];
      snprintf(url, sizeof url, "jf://items/%s?type=%s", id, qtype);
      snprintf(key, sizeof key, "jf_cat_%.32s", id);
      make_def(&out[n], nm, dtype, url, key, 1);
      if (addon) copy_str(addon[n], 64, "Jellyfin");
      n++;
    }
  }
  if (n == 0 && n < max) {
    const char *dtype = (type && !strcmp(type, "series")) ? "series" : "movie";
    char url[128];
    snprintf(url, sizeof url, "jf://items/all?type=%s", dtype);
    make_def(&out[n], !strcmp(dtype, "series") ? "All Series" : "All Movies", dtype, url, "jf_cat_all", 1);
    if (addon) copy_str(addon[n], 64, "Jellyfin");
    n++;
  }
  return n;
}

int sb_disc_genres(char (*out)[48], int max, const char *type) {
  (void)type;
  int n = 0;
  const cJSON *genres = store_node("jfGenres"), *g;
  if (cJSON_IsArray(genres)) {
    cJSON_ArrayForEach(g, genres) {
      if (n >= max) break;
      if (cJSON_IsString(g) && g->valuestring[0]) copy_str(out[n++], 48, g->valuestring);
    }
  }
  if (!n) {
    static const char *const D[] = {
      "Action", "Adventure", "Animation", "Comedy", "Crime", "Documentary",
      "Drama", "Family", "Fantasy", "History", "Horror", "Mystery",
      "Romance", "Sci-Fi", "Thriller", "War", "Western"
    };
    for (int i = 0; i < (int)(sizeof D / sizeof *D) && n < max; i++) copy_str(out[n++], 48, D[i]);
  }
  return n;
}

int sb_disc_cat_genres(const CatalogDef *d, char (*out)[48], int max, int *required) {
  if (required) *required = 0;
  return sb_disc_genres(out, max, d ? d->type : "movie");
}

void sb_disc_with_genre(CatalogDef *d, const char *genre) {
  if (!d || !genre || !*genre) return;
  char enc[160];
  urlenc(genre, enc, sizeof enc);
  size_t l = strlen(d->url);
  snprintf(d->url + l, sizeof d->url - l, "%sgenre=%s", strchr(d->url, '?') ? "&" : "?", enc);
  snprintf(d->extra, sizeof d->extra, "genre=%s", enc);
}

int sb_disc_defs(CatalogDef *out, int max) {
  return sb_disc_cats(NULL, out, NULL, max);
}

int sb_disc_defs_f(CatalogDef *out, int max, const char *type, const char *genre) {
  int n = sb_disc_cats(type, out, NULL, max);
  if (genre && *genre) {
    for (int i = 0; i < n; i++) sb_disc_with_genre(&out[i], genre);
  }
  return n;
}

int sb_search_defs(const char *q, CatalogDef *out, int max) {
  if (max <= 0) return 0;
  char enc[300], url[512];
  urlenc(q ? q : "", enc, sizeof enc);
  snprintf(url, sizeof url, "jf://search?q=%s", enc);
  make_def(&out[0], "Jellyfin", "movie", url, "jf_search", 0);
  return 1;
}

/* ---- item / metadata conversion ----------------------------------------------------------- */
void sb_meta_line(const cJSON *m, char *out, size_t cap) {
  const char *rel = js_str(m, "releaseInfo", NULL);
  char yr[32] = "";
  if (rel && *rel) copy_str(yr, sizeof yr, rel);
  else {
    double y = js_num(m, "year", 0);
    if (y) snprintf(yr, sizeof yr, "%d", (int)y);
    else copy_str(yr, sizeof yr, js_str(m, "year", ""));
  }
  const char *rt = js_str(m, "runtime", "");
  const cJSON *ir = cJSON_GetObjectItemCaseSensitive(m, "imdbRating");
  char irs[16] = "";
  if (cJSON_IsNumber(ir) && ir->valuedouble > 0) snprintf(irs, sizeof irs, "%.1f", ir->valuedouble);
  else if (cJSON_IsString(ir) && ir->valuestring[0]) copy_str(irs, sizeof irs, ir->valuestring);
  snprintf(out, cap, "%s%s%s%s%s%s",
           yr, (*yr && (*rt || *irs)) ? "   " : "",
           rt, (*rt && *irs) ? "   " : "",
           *irs ? "IMDb " : "", irs);
}

void sb_fill_item(Item *it, const cJSON *m, const char *type) {
  memset(it, 0, sizeof *it);
  copy_str(it->id, sizeof it->id, js_str(m, "id", js_str(m, "_id", "")));
  copy_str(it->type, sizeof it->type, js_str(m, "type", type ? type : ""));
  copy_str(it->name, sizeof it->name, js_str(m, "name", ""));
  copy_str(it->poster, sizeof it->poster, js_str(m, "poster", ""));
  copy_str(it->background, sizeof it->background, js_str(m, "background", ""));
  copy_str(it->logo, sizeof it->logo, js_str(m, "logo", ""));
  copy_str(it->description, sizeof it->description, js_str(m, "description", ""));
  const char *ml = js_str(m, "metaLine", NULL);
  if (ml) copy_str(it->metaLine, sizeof it->metaLine, ml);
  else sb_meta_line(m, it->metaLine, sizeof it->metaLine);
  const char *ps = js_str(m, "posterShape", "");
  it->shape = !strcmp(ps, "landscape") ? 1 : !strcmp(ps, "square") ? 2 : 0;
}

void itemlist_free(ItemList *l) { if (l) { free(l->items); free(l); } }
void itemlist_clear(ItemList *l) { if (l) { free(l->items); l->items = NULL; l->n = 0; } }

static void jf_item_to_sb(const cJSON *j, Item *it) {
  memset(it, 0, sizeof *it);
  if (!cJSON_IsObject(j)) return;
  const char *srv = jf_server_url();
  const char *jtype = js_str(j, "Type", "");
  const char *id = js_str(j, "Id", "");
  int isEp = !strcmp(jtype, "Episode");
  int isSeason = !strcmp(jtype, "Season");

  if (isEp || isSeason) {
    const char *sid = js_str(j, "SeriesId", "");
    copy_str(it->id, sizeof it->id, *sid ? sid : id);
    copy_str(it->type, sizeof it->type, "series");
    copy_str(it->name, sizeof it->name, js_str(j, "SeriesName", js_str(j, "Name", "")));
    if (isEp) {
      copy_str(it->videoId, sizeof it->videoId, id);
      it->ep = (int)js_num(j, "IndexNumber", 0);
      copy_str(it->epName, sizeof it->epName, js_str(j, "Name", ""));
    } else {
      copy_str(it->videoId, sizeof it->videoId, *sid ? sid : id);
    }
    const char *artId = *sid ? sid : id;
    jf_image_url(srv, artId, "Primary", "fillHeight=450&quality=90", it->poster, sizeof it->poster);
    jf_image_url(srv, artId, "Backdrop/0", "maxWidth=1280&quality=80", it->background, sizeof it->background);
    jf_image_url(srv, artId, "Logo", "maxWidth=500", it->logo, sizeof it->logo);
  } else {
    copy_str(it->id, sizeof it->id, id);
    copy_str(it->type, sizeof it->type, !strcmp(jtype, "Series") ? "series" : "movie");
    copy_str(it->name, sizeof it->name, js_str(j, "Name", ""));
    copy_str(it->videoId, sizeof it->videoId, id);
    jf_image_url(srv, id, "Primary", "fillHeight=450&quality=90", it->poster, sizeof it->poster);
    const cJSON *bdt = js_arr(j, "BackdropImageTags");
    if (bdt && cJSON_GetArraySize(bdt) > 0) {
      jf_image_url(srv, id, "Backdrop/0", "maxWidth=1280&quality=80", it->background, sizeof it->background);
    } else {
      const char *pbid = js_str(j, "ParentBackdropItemId", "");
      jf_image_url(srv, *pbid ? pbid : id, "Backdrop/0", "maxWidth=1280&quality=80", it->background, sizeof it->background);
    }
    const cJSON *tags = js_obj(j, "ImageTags");
    if (js_str(tags, "Logo", NULL)) {
      jf_image_url(srv, id, "Logo", "maxWidth=500", it->logo, sizeof it->logo);
    }
  }

  copy_str(it->description, sizeof it->description, js_str(j, "Overview", ""));

  int yr = (int)js_num(j, "ProductionYear", 0);
  double ticks = js_num(j, "RunTimeTicks", 0);
  int mins = ticks > 0 ? (int)(ticks / 600000000.0 + 0.5) : 0;
  double rating = js_num(j, "CommunityRating", 0);

  char ys[16] = "", rts[32] = "", rs[24] = "";
  if (yr > 0) snprintf(ys, sizeof ys, "%d", yr);
  if (mins > 0) snprintf(rts, sizeof rts, "%d min", mins);
  if (rating > 0) snprintf(rs, sizeof rs, "%.1f", rating);
  snprintf(it->metaLine, sizeof it->metaLine, "%s%s%s%s%s%s",
           ys, (*ys && (*rts || *rs)) ? "   " : "",
           rts, (*rts && *rs) ? "   " : "",
           *rs ? "IMDb " : "", rs);

  const cJSON *ud = js_obj(j, "UserData");
  if (ud) {
    double posTicks = js_num(ud, "PlaybackPositionTicks", 0);
    if (posTicks > 0 && ticks > 0) {
      it->progress = (float)(posTicks / ticks);
      it->left = (float)((ticks - posTicks) / 600000000.0);
      it->cw = 1;
    }
  }
}

/* ---- pictures & runtime ------------------------------------------------------------------- */
const char *sb_poster_of(const Item *it, char *buf, size_t cap) {
  copy_str(buf, cap, it ? it->poster : "");
  return buf;
}

const char *sb_bg_small(const Item *it, char *buf, size_t cap) {
  if (!it) { if (cap) buf[0] = 0; return buf; }
  copy_str(buf, cap, it->background[0] ? it->background : it->poster);
  return buf;
}

const char *sb_bg_mid(const Item *it, char *buf, size_t cap) {
  return sb_bg_small(it, buf, cap);
}

const char *sb_logo_of(const Item *it, char *buf, size_t cap) {
  copy_str(buf, cap, it ? it->logo : "");
  return buf;
}

static int unit_at(const char *q, char u, const char *longs[]) {
  if (*q != u) return 0;
  q++;
  for (int i = 0; longs[i]; i++) {
    size_t n = strlen(longs[i]);
    if (!strncmp(q, longs[i], n)) { q += n; break; }
  }
  return !(*q >= 'a' && *q <= 'z');
}

int sb_runtime_min(const char *s) {
  if (!s) return 0;
  char buf[128];
  copy_str(buf, sizeof buf, s);
  for (char *q = buf; *q; q++) if (*q >= 'A' && *q <= 'Z') *q += 32;
  for (char *q = buf; *q; q++) {
    int i = 0;
    while (q[i] >= '0' && q[i] <= '9') i++;
    if (i == 4 && (q == buf || !(q[-1] >= '0' && q[-1] <= '9'))) {
      char *e = q + 4;
      while (*e == ' ') e++;
      if (*e == '-' || !strncmp(e, "\xe2\x80\x93", 3)) {
        e += *e == '-' ? 1 : 3;
        while (*e == ' ') e++;
        int j = 0;
        while (e[j] >= '0' && e[j] <= '9') j++;
        if (j == 4) e += 4;
        memset(q, ' ', (size_t)(e - q));
        q = e - 1;
      }
    }
  }
  static const char *HL[] = { "ours", "our", "rs", "r", NULL };
  static const char *ML[] = { "inutes", "inute", "ins", "in", NULL };
  int h = -1, m = -1;
  for (const char *q = buf; *q; q++) {
    if (!(*q >= '0' && *q <= '9') || (q > buf && q[-1] >= '0' && q[-1] <= '9')) continue;
    int v = atoi(q);
    const char *e = q;
    while (*e >= '0' && *e <= '9') e++;
    while (*e == ' ') e++;
    if (h < 0 && unit_at(e, 'h', HL)) h = v;
    else if (m < 0 && unit_at(e, 'm', ML)) m = v;
  }
  if (h < 0 && m < 0) return 0;
  return (h > 0 ? h * 60 : 0) + (m > 0 ? m : 0);
}

void sb_fmt_runtime(int mn, char *out, size_t cap) {
  if (mn <= 0) { if (cap) out[0] = 0; return; }
  char h[8], m[8];
  snprintf(h, sizeof h, "%d", mn / 60);
  snprintf(m, sizeof m, "%d", mn % 60);
  if (mn / 60) copy_str(out, cap, mn % 60 ? T2("{h}h {m}min", "h", h, "m", m) : T1("{h}h", "h", h));
  else copy_str(out, cap, T1("{m}min", "m", m));
}

/* ---- catalogs ----------------------------------------------------------------------------- */
static void url_param(const char *url, const char *name, char *out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!url) return;
  const char *q = strchr(url, '?');
  if (!q) return;
  q++;
  size_t nl = strlen(name);
  while (*q) {
    const char *amp = strchr(q, '&');
    size_t seg = amp ? (size_t)(amp - q) : strlen(q);
    if (seg > nl && !strncmp(q, name, nl) && q[nl] == '=') {
      const char *v = q + nl + 1;
      size_t vl = seg - nl - 1;
      if (vl >= cap) vl = cap - 1;
      memcpy(out, v, vl);
      out[vl] = 0;
      return;
    }
    if (!amp) break;
    q = amp + 1;
  }
}

static int build_jf_catalog_url(const char *jfUrl, const char *type, int skip, int limit, char *out, size_t cap) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !sb_auth_key()) return 0;

  char ptype[24], genre[160], qterm[300];
  url_param(jfUrl, "type", ptype, sizeof ptype);
  url_param(jfUrl, "genre", genre, sizeof genre);
  url_param(jfUrl, "q", qterm, sizeof qterm);
  const char *useType = ptype[0] ? ptype : (type && *type ? type : "movie");
  const char *jfTypes = !strcmp(useType, "series") ? "Series" : "Movie";
  const char *fields = "Overview,Genres,ProductionYear,CommunityRating,OfficialRating,RunTimeTicks,UserData,ImageTags,BackdropImageTags";

  /* Map legacy Cinemeta URLs (e.g. Discover featured spotlight) into Jellyfin featured */
  if (!strncmp(jfUrl, CINEMETA, strlen(CINEMETA))) {
    int isSer = strstr(jfUrl, "/series/") != NULL;
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true&IncludeItemTypes=%s&SortBy=Random&Limit=%d&Fields=%s",
             srv, uid, isSer ? "Series" : "Movie", limit, fields);
    return 1;
  }

  if (!strncmp(jfUrl, "jf://nextup", 11)) {
    snprintf(out, cap, "%s/Shows/NextUp?UserId=%s&Limit=%d&Fields=%s", srv, uid, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://favorites", 14)) {
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true&Filters=IsFavorite&IncludeItemTypes=Movie,Series,Video,MusicVideo&SortBy=DateCreated,SortName&SortOrder=Descending&Limit=%d&Fields=%s",
             srv, uid, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://watched", 12)) {
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true&Filters=IsPlayed&IncludeItemTypes=Movie,Series,Video,MusicVideo&SortBy=DatePlayed,DateCreated&SortOrder=Descending&Limit=%d&Fields=%s",
             srv, uid, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://toprated", 13)) {
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true&IncludeItemTypes=%s&SortBy=CommunityRating,SortName&SortOrder=Descending&Limit=%d&Fields=%s",
             srv, uid, jfTypes, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://latest/", 12)) {
    const char *pid = jfUrl + 12;
    size_t plen = strcspn(pid, "?&");
    snprintf(out, cap,
             "%s/Users/%s/Items/Latest?ParentId=%.*s&GroupItems=true&Limit=%d&Fields=%s",
             srv, uid, (int)plen, pid, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://items/", 11)) {
    const char *pid = jfUrl + 11;
    size_t plen = strcspn(pid, "?&");
    char par[96] = "";
    if (!(plen == 3 && !strncmp(pid, "all", 3))) {
      snprintf(par, sizeof par, "&ParentId=%.*s", (int)plen, pid);
    }
    char gpart[200] = "";
    if (genre[0]) snprintf(gpart, sizeof gpart, "&Genres=%s", genre);
    const char *itemTypes = !strcmp(useType, "boxsets") ? "BoxSet"
                          : !strcmp(useType, "homevideos") ? "Video"
                          : !strcmp(useType, "musicvideos") ? "MusicVideo"
                          : (!strcmp(useType, "all") || !ptype[0]) ? "Movie,Series,Video,MusicVideo"
                          : jfTypes;
    char sortKey[32];
    url_param(jfUrl, "sort", sortKey, sizeof sortKey);
    const char *sortParams = !strcmp(sortKey, "watched") ? "SortBy=DatePlayed,DateCreated&SortOrder=Descending"
                           : !strcmp(sortKey, "az") ? "SortBy=SortName&SortOrder=Ascending"
                           : !strcmp(sortKey, "year") ? "SortBy=ProductionYear,SortName&SortOrder=Descending"
                           : "SortBy=DateCreated,SortName&SortOrder=Descending";
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true%s&IncludeItemTypes=%s%s&%s&StartIndex=%d&Limit=%d&Fields=%s",
             srv, uid, par, itemTypes, gpart, sortParams, skip, limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://featured/", 14)) {
    int isSer = !strncmp(jfUrl + 14, "series", 6);
    snprintf(out, cap,
             "%s/Users/%s/Items?Recursive=true&IncludeItemTypes=%s&SortBy=Random&Limit=%d&Fields=%s",
             srv, uid, isSer ? "Series" : "Movie", limit, fields);
    return 1;
  }
  if (!strncmp(jfUrl, "jf://search", 11)) {
    snprintf(out, cap,
             "%s/Users/%s/Items?SearchTerm=%s&Recursive=true&IncludeItemTypes=Movie,Series,Video,MusicVideo&Limit=%d&Fields=%s",
             srv, uid, qterm, limit, fields);
    return 1;
  }
  return 0;
}

typedef struct {
  int isPage;
  void (*cbCat)(ItemList *, int, void *);
  void (*cbPage)(ItemList *, int, void *);
  void *ud;
  int skip;
} CatReq;

static void on_jf_catalog(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  CatReq *r = ud;
  int ok2 = st >= 200 && st < 300;
  cJSON *j = ok2 ? net_json(b) : NULL;
  const cJSON *arr = cJSON_IsArray(j) ? j : js_arr(j, "Items");
  int totalRec = (int)js_num(j, "TotalRecordCount", arr ? cJSON_GetArraySize(arr) : 0);

  if (!ok2 && r->isPage) {
    net_json_free(j);
    r->cbPage(NULL, 0, r->ud);
    free(r);
    return;
  }

  int cnt = arr ? cJSON_GetArraySize(arr) : 0;
  ItemList *l = calloc(1, sizeof *l);
  l->items = calloc((size_t)(cnt > 0 ? cnt : 1), sizeof(Item));
  l->total = totalRec;
  if (!ok2 && !r->isPage) l->total = -1;

  const cJSON *x;
  if (arr) {
    cJSON_ArrayForEach(x, arr) {
      if (l->n >= cnt) break;
      Item it;
      jf_item_to_sb(x, &it);
      if (it.id[0]) l->items[l->n++] = it;
    }
  }
  net_json_free(j);

  if (r->isPage) {
    int more = (r->skip + l->n < totalRec) ? 1 : 0;
    r->cbPage(l, more, r->ud);
  } else {
    r->cbCat(l, 0, r->ud);
  }
  free(r);
}

void sb_catalog_url(const char *url, const char *type, int n, void (*cb)(ItemList *list, int cached, void *ud), void *ud) {
  char httpUrl[1024], hdr[512];
  int lim = n > 0 ? n : 24;
  if (!build_jf_catalog_url(url, type, 0, lim, httpUrl, sizeof httpUrl)) {
    ItemList *empty = calloc(1, sizeof *empty);
    empty->items = calloc(1, sizeof(Item));
    empty->total = -1;
    cb(empty, 0, ud);
    return;
  }
  jf_auth_header(hdr, sizeof hdr);
  CatReq *r = calloc(1, sizeof *r);
  r->isPage = 0;
  r->cbCat = cb;
  r->ud = ud;
  net_get_hdr(httpUrl, hdr, on_jf_catalog, r);
}

void sb_catalog_recheck(const char *url, const char *type, int n, void (*cb)(ItemList *list, int cached, void *ud), void *ud) {
  sb_catalog_url(url, type, n, cb, ud);
}

void sb_catalog(const CatalogDef *def, void (*cb)(ItemList *list, int cached, void *ud), void *ud) {
  if (!def) return;
  sb_catalog_url(def->url, def->type, 20, cb, ud);
}

void sb_catalog_page(const CatalogDef *def, int skip, void (*cb)(ItemList *list, int more, void *ud), void *ud) {
  char httpUrl[1024], hdr[512];
  if (!def || !build_jf_catalog_url(def->url, def->type, skip, 40, httpUrl, sizeof httpUrl)) {
    cb(NULL, 0, ud);
    return;
  }
  jf_auth_header(hdr, sizeof hdr);
  CatReq *r = calloc(1, sizeof *r);
  r->isPage = 1;
  r->cbPage = cb;
  r->ud = ud;
  r->skip = skip;
  net_get_hdr(httpUrl, hdr, on_jf_catalog, r);
}

/* ---- metadata cache & Jellyfin detail fetch ----------------------------------------------- */
#define META_CAP 64
typedef struct { char key[SB_ID + 32]; cJSON *meta; unsigned use; } MetaEnt;
static MetaEnt metaMem[META_CAP];
static unsigned metaUse, metaVer = 1;

static void meta_clear_all(void) {
  for (int i = 0; i < META_CAP; i++) {
    if (metaMem[i].meta) {
      cJSON_Delete(metaMem[i].meta);
      metaMem[i].meta = NULL;
    }
    metaMem[i].key[0] = 0;
    metaMem[i].use = 0;
  }
  metaVer++;
}

static int meta_slot(const char *type, const char *id) {
  if (!id || !*id) return -1;
  char k[SB_ID + 32];
  snprintf(k, sizeof k, "%s_%s", type ? type : "", id);
  for (int i = 0; i < META_CAP; i++) {
    if (metaMem[i].meta && !strcmp(metaMem[i].key, k)) {
      metaMem[i].use = ++metaUse;
      return i;
    }
  }
  size_t idl = strlen(id);
  for (int i = 0; i < META_CAP; i++) {
    if (metaMem[i].meta) {
      const char *us = strchr(metaMem[i].key, '_');
      if (us && strlen(us + 1) == idl && !strcmp(us + 1, id)) {
        metaMem[i].use = ++metaUse;
        return i;
      }
    }
  }
  return -1;
}

cJSON *sb_meta_cached(const char *type, const char *id) {
  int i = meta_slot(type, id);
  return i >= 0 ? metaMem[i].meta : NULL;
}

static void meta_put(const char *k, cJSON *m) {
  metaVer++;
  int slot = 0;
  unsigned old = 0xffffffffu;
  for (int i = 0; i < META_CAP; i++) {
    if (!metaMem[i].meta) { slot = i; break; }
    if (!strcmp(metaMem[i].key, k)) { slot = i; break; }
    if (metaMem[i].use < old) { old = metaMem[i].use; slot = i; }
  }
  if (metaMem[slot].meta) cJSON_Delete(metaMem[slot].meta);
  copy_str(metaMem[slot].key, sizeof metaMem[slot].key, k);
  metaMem[slot].meta = m;
  metaMem[slot].use = ++metaUse;
}

void sb_meta_tick(void) {}

const char *sb_host_class(const char *u) {
  if (!u || !*u) return "?";
  const char *h = strstr(u, "://");
  h = h ? h + 3 : u;
  size_t hl = strcspn(h, "/:?#");
  char host[128];
  snprintf(host, sizeof host, "%.*s", (int)(hl < 127 ? hl : 127), h);
  for (char *c = host; *c; c++) *c = (char)tolower((unsigned char)*c);
  if (!strcmp(host, "localhost") || !strncmp(host, "127.", 4)) return "localhost";
  if (!strncmp(host, "192.168.", 8) || !strncmp(host, "10.", 3) ||
      (!strncmp(host, "172.", 4) && atoi(host + 4) >= 16 && atoi(host + 4) <= 31) ||
      strstr(host, ".local"))
    return "self-hosted (home network)";
  return "hosted";
}

static cJSON *jf_meta_convert(const cJSON *j, const char *fallbackType) {
  const char *srv = jf_server_url();
  const char *id = js_str(j, "Id", "");
  const char *jtype = js_str(j, "Type", "");
  const char *type = !strcmp(jtype, "Series") ? "series"
                   : !strcmp(jtype, "Movie") ? "movie"
                   : (fallbackType && *fallbackType ? fallbackType : "movie");

  cJSON *m = cJSON_CreateObject();
  cJSON_AddStringToObject(m, "id", id);
  cJSON_AddStringToObject(m, "type", type);
  cJSON_AddStringToObject(m, "name", js_str(j, "Name", ""));
  cJSON_AddStringToObject(m, "description", js_str(j, "Overview", ""));

  char url[512];
  jf_image_url(srv, id, "Primary", "fillHeight=600&quality=90", url, sizeof url);
  cJSON_AddStringToObject(m, "poster", url);
  jf_image_url(srv, id, "Backdrop/0", "maxWidth=1280&quality=80", url, sizeof url);
  cJSON_AddStringToObject(m, "background", url);
  const cJSON *tags = js_obj(j, "ImageTags");
  if (js_str(tags, "Logo", NULL)) {
    jf_image_url(srv, id, "Logo", "maxWidth=500", url, sizeof url);
    cJSON_AddStringToObject(m, "logo", url);
  }

  int yr = (int)js_num(j, "ProductionYear", 0);
  if (yr > 0) {
    char ys[16];
    snprintf(ys, sizeof ys, "%d", yr);
    cJSON_AddStringToObject(m, "releaseInfo", ys);
    cJSON_AddNumberToObject(m, "year", yr);
  }
  double ticks = js_num(j, "RunTimeTicks", 0);
  if (ticks > 0) {
    char rts[32];
    snprintf(rts, sizeof rts, "%d min", (int)(ticks / 600000000.0 + 0.5));
    cJSON_AddStringToObject(m, "runtime", rts);
  }
  double cr = js_num(j, "CommunityRating", 0);
  if (cr > 0) {
    char crs[16];
    snprintf(crs, sizeof crs, "%.1f", cr);
    cJSON_AddStringToObject(m, "imdbRating", crs);
  }
  double critic = js_num(j, "CriticRating", 0);
  if (critic > 0) {
    cJSON_AddNumberToObject(m, "criticRating", critic);
  }
  const cJSON *pids = js_obj(j, "ProviderIds");
  if (pids) {
    const char *imdb = js_str(pids, "Imdb", NULL);
    if (imdb && *imdb) cJSON_AddStringToObject(m, "imdb_id", imdb);
    const char *tmdb = js_str(pids, "Tmdb", NULL);
    if (tmdb && *tmdb) {
      int tid = atoi(tmdb);
      if (tid > 0) cJSON_AddNumberToObject(m, "moviedb_id", tid);
    }
  }
  const char *off = js_str(j, "OfficialRating", NULL);
  if (off && *off) cJSON_AddStringToObject(m, "certification", off);

  const cJSON *genres = js_arr(j, "Genres");
  if (genres) cJSON_AddItemToObject(m, "genres", cJSON_Duplicate(genres, 1));

  const cJSON *ppl = js_arr(j, "People"), *p;
  if (ppl) {
    cJSON *cast = cJSON_CreateArray();
    cJSON *dirs = cJSON_CreateArray();
    cJSON_ArrayForEach(p, ppl) {
      const char *nm = js_str(p, "Name", "");
      const char *pt = js_str(p, "Type", "");
      if (!*nm) continue;
      if (!strcmp(pt, "Director")) cJSON_AddItemToArray(dirs, cJSON_CreateString(nm));
      else if (!strcmp(pt, "Actor")) cJSON_AddItemToArray(cast, cJSON_CreateString(nm));
    }
    cJSON_AddItemToObject(m, "cast", cast);
    cJSON_AddItemToObject(m, "director", dirs);
  }

  const cJSON *ud = js_obj(j, "UserData");
  if (ud) {
    cJSON_AddBoolToObject(m, "_jfPlayed", js_bool(ud, "Played", 0));
    cJSON_AddNumberToObject(m, "_jfPosTicks", js_num(ud, "PlaybackPositionTicks", 0));
    cJSON_AddNumberToObject(m, "_jfDurTicks", ticks);
  }
  return m;
}

static void lib_sync_from_meta(const cJSON *m);

typedef struct {
  char type[16], id[SB_ID], key[SB_ID + 32];
  void (*cb)(cJSON *, void *);
  void *ud;
  cJSON *meta;
} MetaReq;

static void on_jf_episodes(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  MetaReq *r = ud;
  const char *srv = jf_server_url();
  if (st >= 200 && st < 300) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items"), *ep;
    cJSON *videos = cJSON_CreateArray();
    if (items) {
      cJSON_ArrayForEach(ep, items) {
        const char *eid = js_str(ep, "Id", "");
        if (!*eid) continue;
        cJSON *v = cJSON_CreateObject();
        cJSON_AddStringToObject(v, "id", eid);
        cJSON_AddNumberToObject(v, "season", js_num(ep, "ParentIndexNumber", 1));
        cJSON_AddNumberToObject(v, "episode", js_num(ep, "IndexNumber", 0));
        const char *nm = js_str(ep, "Name", "");
        cJSON_AddStringToObject(v, "name", nm);
        cJSON_AddStringToObject(v, "title", nm);
        cJSON_AddStringToObject(v, "overview", js_str(ep, "Overview", ""));
        char thumb[512];
        jf_image_url(srv, eid, "Primary", "fillWidth=600&quality=85", thumb, sizeof thumb);
        cJSON_AddStringToObject(v, "thumbnail", thumb);
        const char *prem = js_str(ep, "PremiereDate", NULL);
        if (prem && *prem) cJSON_AddStringToObject(v, "released", prem);
        double ecr = js_num(ep, "CommunityRating", 0);
        if (ecr > 0) {
          char ecrs[16];
          snprintf(ecrs, sizeof ecrs, "%.1f", ecr);
          cJSON_AddStringToObject(v, "rating", ecrs);
        }
        const cJSON *eud = js_obj(ep, "UserData");
        cJSON_AddBoolToObject(v, "_jfPlayed", eud ? js_bool(eud, "Played", 0) : 0);
        cJSON_AddNumberToObject(v, "_jfPosTicks", eud ? js_num(eud, "PlaybackPositionTicks", 0) : 0);
        cJSON_AddNumberToObject(v, "_jfDurTicks", js_num(ep, "RunTimeTicks", 0));
        cJSON_AddItemToArray(videos, v);
      }
    }
    cJSON_AddItemToObject(r->meta, "videos", videos);
    net_json_free(j);
  }
  lib_sync_from_meta(r->meta);
  meta_put(r->key, r->meta);
  r->cb(r->meta, r->ud);
  free(r);
}

static void on_jf_item_meta(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  MetaReq *r = ud;
  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  if (!j || !js_str(j, "Id", NULL)) {
    net_json_free(j);
    r->cb(NULL, r->ud);
    free(r);
    return;
  }
  r->meta = jf_meta_convert(j, r->type);
  const char *jtype = js_str(j, "Type", "");
  int isSeries = !strcmp(jtype, "Series") || !strcmp(r->type, "series");
  net_json_free(j);

  if (isSeries) {
    char url[600], hdr[512];
    snprintf(url, sizeof url,
             "%s/Shows/%s/Episodes?UserId=%s&Fields=Overview,RunTimeTicks,UserData",
             jf_server_url(), r->id, sb_user_id());
    jf_auth_header(hdr, sizeof hdr);
    net_get_hdr(url, hdr, on_jf_episodes, r);
    return;
  }

  lib_sync_from_meta(r->meta);
  meta_put(r->key, r->meta);
  r->cb(r->meta, r->ud);
  free(r);
}

void sb_meta(const char *type, const char *id, void (*cb)(cJSON *meta, void *ud), void *ud) {
  cJSON *m = sb_meta_cached(type, id);
  if (m) { cb(m, ud); return; }

  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !id || !*id || !sb_auth_key()) {
    cb(NULL, ud);
    return;
  }
  MetaReq *r = calloc(1, sizeof *r);
  copy_str(r->type, sizeof r->type, type);
  copy_str(r->id, sizeof r->id, id);
  snprintf(r->key, sizeof r->key, "%s_%s", type ? type : "", id);
  r->cb = cb;
  r->ud = ud;

  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Users/%s/Items/%s", srv, uid, id);
  jf_auth_header(hdr, sizeof hdr);
  net_get_hdr(url, hdr, on_jf_item_meta, r);
}

/* ---- library, Continue Watching, watched & progress sync ---------------------------------- */
static cJSON *lib_arr(void) {
  cJSON *l = store_node("lib");
  if (!cJSON_IsObject(l)) {
    l = cJSON_CreateObject();
    store_set_node("lib", l);
  }
  return l;
}

cJSON *lib_get(const char *id) {
  return id ? cJSON_GetObjectItemCaseSensitive(lib_arr(), id) : NULL;
}

int lib_has(const char *id) {
  cJSON *it = lib_get(id);
  return it && !js_bool(it, "removed", 1);
}

void lib_invalidate(void) { libVer++; }
unsigned lib_version(void) { return libVer; }

static void on_switch_sync(int changed, void *ud) {
  (void)changed; (void)ud;
  libVer++;
  board_invalidate();
  if ((SCR == SCR_HOME || SCR == SCR_LIB) && !player_open()) board_rebuild();
}

static void on_person(void) {
  jf_account_apply_active();
  meta_clear_all();
  libVer++;
  board_invalidate();
  notify_refresh();
  if (sb_signed_in()) {
    sb_sync_addons(on_switch_sync, NULL);
    sb_pull_library(on_switch_sync, NULL);
  }
}

void sb_profiles_init(void) {
  profiles_on_switch(on_person);
  profsync_init();
}

int sb_hidden_id(const char *id) {
  (void)id;
  return 0;
}

void lib_save(cJSON *it) {
  if (!it) return;
  char iso[40];
  now_iso(iso, sizeof iso);
  set_str(it, "_mtime", iso);
  libVer++;
  store_set_node("lib", store_node("lib"));
}

cJSON *lib_new_item(const Item *it) {
  char iso[40];
  now_iso(iso, sizeof iso);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "_id", it ? it->id : "");
  cJSON_AddStringToObject(o, "name", it ? it->name : "");
  cJSON_AddStringToObject(o, "type", it && it->type[0] ? it->type : "movie");
  cJSON_AddStringToObject(o, "poster", it ? it->poster : "");
  cJSON_AddStringToObject(o, "posterShape", "poster");
  cJSON_AddStringToObject(o, "background", it ? it->background : "");
  cJSON_AddStringToObject(o, "logo", it ? it->logo : "");
  cJSON_AddStringToObject(o, "year", "");
  cJSON_AddBoolToObject(o, "removed", 1);
  cJSON_AddBoolToObject(o, "temp", 1);
  cJSON_AddStringToObject(o, "_ctime", iso);
  cJSON_AddStringToObject(o, "_mtime", iso);
  cJSON *s = cJSON_CreateObject();
  cJSON_AddStringToObject(s, "lastWatched", iso);
  cJSON_AddNumberToObject(s, "timeWatched", 0);
  cJSON_AddNumberToObject(s, "timeOffset", 0);
  cJSON_AddNumberToObject(s, "overallTimeWatched", 0);
  cJSON_AddNumberToObject(s, "timesWatched", 0);
  cJSON_AddNumberToObject(s, "flaggedWatched", 0);
  cJSON_AddNumberToObject(s, "duration", 0);
  cJSON_AddStringToObject(s, "video_id", "");
  cJSON_AddStringToObject(s, "watched", "");
  cJSON_AddBoolToObject(s, "noNotif", 0);
  cJSON_AddItemToObject(o, "state", s);
  if (it && it->id[0]) cJSON_AddItemToObject(lib_arr(), it->id, o);
  return o;
}

static void jf_favorite_push(const char *id, int on) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !id || !*id || !sb_auth_key()) return;
  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Users/%s/FavoriteItems/%s", srv, uid, id);
  jf_auth_header(hdr, sizeof hdr);
  net_send(on ? "POST" : "DELETE", url, hdr, "", 0, 10000, NULL, NULL);
}

static void jf_played_push(const char *id, int on) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !id || !*id || !sb_auth_key()) return;
  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Users/%s/PlayedItems/%s", srv, uid, id);
  jf_auth_header(hdr, sizeof hdr);
  net_send(on ? "POST" : "DELETE", url, hdr, "", 0, 10000, NULL, NULL);
}

static void lib_sync_from_meta(const cJSON *m) {
  if (!m) return;
  const char *id = js_str(m, "id", "");
  const char *type = js_str(m, "type", "movie");
  if (!*id) return;
  int played = js_bool(m, "_jfPlayed", 0);
  double posTicks = js_num(m, "_jfPosTicks", 0);
  double durTicks = js_num(m, "_jfDurTicks", 0);
  int anyEpPlayed = 0;
  const cJSON *videos = js_arr(m, "videos"), *v;
  if (videos) {
    cJSON_ArrayForEach(v, videos) {
      if (js_bool(v, "_jfPlayed", 0) || js_num(v, "_jfPosTicks", 0) > 0) {
        anyEpPlayed = 1;
        break;
      }
    }
  }
  cJSON *l = lib_get(id);
  if (!l && !played && !(posTicks > 0) && !anyEpPlayed) return;
  if (!l) {
    Item it;
    sb_fill_item(&it, m, type);
    l = lib_new_item(&it);
  }
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  if (!s) { s = cJSON_CreateObject(); cJSON_AddItemToObject(l, "state", s); }
  if (played && strcmp(type, "series")) set_num(s, "timesWatched", 1);
  if (posTicks > 0 && durTicks > 0 && strcmp(type, "series")) {
    set_num(s, "timeOffset", posTicks / 10000.0);
    set_num(s, "duration", durTicks / 10000.0);
    set_str(s, "video_id", id);
  }
  libVer++;
}

void lib_toggle(const Item *it) {
  if (!it || !it->id[0]) return;
  cJSON *l = lib_get(it->id);
  int currentlyIn = l && !js_bool(l, "removed", 1);
  if (currentlyIn) {
    set_bool(l, "removed", 1);
    set_bool(l, "_jfFav", 0);
    lib_save(l);
    jf_favorite_push(it->id, 0);
    return;
  }
  if (!l) l = lib_new_item(it);
  set_bool(l, "removed", 0);
  set_bool(l, "temp", 0);
  set_bool(l, "_jfFav", 1);
  set_str(l, "name", it->name[0] ? it->name : js_str(l, "name", ""));
  set_str(l, "type", it->type[0] ? it->type : js_str(l, "type", "movie"));
  set_str(l, "poster", it->poster[0] ? it->poster : js_str(l, "poster", ""));
  set_str(l, "posterShape", "poster");
  set_str(l, "background", it->background[0] ? it->background : js_str(l, "background", ""));
  set_str(l, "logo", it->logo[0] ? it->logo : js_str(l, "logo", ""));
  const cJSON *m = sb_meta_cached(it->type, it->id);
  if (m) {
    const char *rel = js_str(m, "releaseInfo", "");
    if (*rel) set_str(l, "year", rel);
  }
  lib_save(l);
  jf_favorite_push(it->id, 1);
}

static void item_from_lib(Item *out, const cJSON *l) {
  memset(out, 0, sizeof *out);
  const cJSON *s = js_obj(l, "state");
  copy_str(out->id, sizeof out->id, js_str(l, "_id", ""));
  copy_str(out->type, sizeof out->type, js_str(l, "type", "movie"));
  copy_str(out->name, sizeof out->name, js_str(l, "name", ""));
  copy_str(out->poster, sizeof out->poster, js_str(l, "poster", ""));
  copy_str(out->background, sizeof out->background, js_str(l, "background", ""));
  copy_str(out->logo, sizeof out->logo, js_str(l, "logo", ""));
  const char *vid = js_str(s, "video_id", "");
  copy_str(out->videoId, sizeof out->videoId, *vid ? vid : out->id);
  double d = js_num(s, "duration", 0), t = js_num(s, "timeOffset", 0);
  out->progress = d > 0 ? (float)(t / d) : 0;
  out->left = d > 0 ? (float)((d - t) / 60000.0) : 0;
}

typedef struct { cJSON *it; double at; } CwPick;
static int cmp_cw(const void *a, const void *b) {
  double x = ((const CwPick *)a)->at, y = ((const CwPick *)b)->at;
  return x < y ? 1 : x > y ? -1 : 0;
}

int lib_cw_items(ItemList *out) {
  cJSON *lib = lib_arr();
  int cap = cJSON_GetArraySize(lib), n = 0;
  CwPick *p = calloc((size_t)(cap > 0 ? cap : 1), sizeof *p);
  const cJSON *it;
  cJSON_ArrayForEach(it, lib) {
    const cJSON *s = js_obj(it, "state");
    if (!s || !js_str(it, "name", "")[0]) continue;
    double to = js_num(s, "timeOffset", 0), d = js_num(s, "duration", 0);
    if (!(to > 0 && d > 0 && to <= d * 0.96)) continue;
    p[n].it = (cJSON *)it;
    double lw = tms(cJSON_GetObjectItemCaseSensitive(s, "lastWatched"));
    double mt = tms(cJSON_GetObjectItemCaseSensitive(it, "_mtime"));
    p[n].at = lw > mt ? lw : mt;
    n++;
  }
  qsort(p, (size_t)n, sizeof *p, cmp_cw);
  if (n > 100) n = 100;
  out->items = calloc((size_t)(n > 0 ? n : 1), sizeof(Item));
  out->n = n;
  for (int i = 0; i < n; i++) {
    item_from_lib(&out->items[i], p[i].it);
    out->items[i].cw = 1;
  }
  free(p);
  return n;
}

int lib_cw_info(const Item *it, CwInfo *out) {
  if (!it || !out) return 0;
  cJSON *l = lib_get(it->id);
  const cJSON *s = js_obj(l, "state");
  if (!s) return 0;
  double to = js_num(s, "timeOffset", 0), d = js_num(s, "duration", 0);
  if (!(to > 0) || !(d > 0) || to > d * 0.96) return 0;
  const char *vid = js_str(s, "video_id", "");
  if (!strcmp(it->type, "series") && !*vid) return 0;
  copy_str(out->vid, sizeof out->vid, *vid ? vid : it->id);
  out->pct = (float)(to / d);
  out->leftMin = (float)((d - to) / 60000.0);
  return 1;
}

/* Playback session tracking for Jellyfin /Sessions/Playing* */
#define PSESS_MAX 32
typedef struct {
  char url[SB_URL_MAX];
  char msId[128];
  char playSessionId[128];
  char playMethod[32];
  char container[24];
  char vcodec[32];
  double bitrate;
  SubEntry *subs;
  int nsubs;
  JfAudioTrack audio[16];
  int naudio;
  int curAudioIdx;
} StreamMeta;
static StreamMeta streamMetas[PSESS_MAX];
static int streamMetaAt;

static const StreamMeta *find_stream_meta(const char *url) {
  if (!url || !*url) return NULL;
  for (int i = 0; i < PSESS_MAX; i++) {
    if (streamMetas[i].url[0] && !strcmp(streamMetas[i].url, url)) return &streamMetas[i];
  }
  return NULL;
}

static char activePlayVid[SB_VID];
static char activePlayMsId[128];
static char activePlaySess[128];
static char activePlayMethod[32];
static double activePlayPosMs;
static int activePlayPaused;
static unsigned progReq;
static volatile int stopPending;
static char lastStopVid[SB_VID], lastStopMsId[128], lastStopSess[128];
static long long lastStopTicks;
static char progVid[SB_VID];
static Uint32 progPushT;

static void on_jf_stop(int st, const unsigned char *b, size_t n, void *ud) {
  (void)st; (void)b; (void)n; (void)ud;
  stopPending = 0;
}

static void jf_delete_active_encodings(const char *sess) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sess || !*sess || !sb_auth_key()) return;
  char devEnc[128], sessEnc[256], url[640], hdr[512];
  urlenc(jf_device_id(), devEnc, sizeof devEnc);
  urlenc(sess, sessEnc, sizeof sessEnc);
  snprintf(url, sizeof url, "%s/Videos/ActiveEncodings?deviceId=%s&playSessionId=%s", srv, devEnc, sessEnc);
  jf_auth_header(hdr, sizeof hdr);
  net_send("DELETE", url, hdr, "", 0, 5000, NULL, NULL);
}

static void send_jf_progress(const char *vid, double toMs) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_signed_in() || !vid || !*vid) return;
  copy_str(progVid, sizeof progVid, vid);
  progPushT = SDL_GetTicks();
  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Sessions/Playing/Progress", srv);
  jf_auth_header(hdr, sizeof hdr);
  long long ticks = toMs > 0 ? (long long)(toMs * 10000.0) : 0;
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "ItemId", vid);
  cJSON_AddStringToObject(o, "MediaSourceId", activePlayMsId[0] ? activePlayMsId : vid);
  if (activePlaySess[0]) cJSON_AddStringToObject(o, "PlaySessionId", activePlaySess);
  cJSON_AddStringToObject(o, "PlayMethod", activePlayMethod[0] ? activePlayMethod : "DirectPlay");
  cJSON_AddNumberToObject(o, "PositionTicks", (double)ticks);
  cJSON_AddBoolToObject(o, "IsPaused", activePlayPaused ? 1 : 0);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  if (progReq) net_cancel(progReq);
  progReq = net_post_hdr_t(url, body, "application/json", hdr, 8000, NULL, NULL);
  free(body);
}

void jf_report_play_start(const char *vid, const char *streamUrl) {
  const char *srv = jf_server_url();
  if (!srv[0] || !vid || !*vid || !sb_auth_key()) return;
  if (progReq) { net_cancel(progReq); progReq = 0; }
  stopPending = 0;
  activePlayPosMs = 0;
  activePlayPaused = 0;
  copy_str(activePlayVid, sizeof activePlayVid, vid);
  const StreamMeta *sm = find_stream_meta(streamUrl);
  copy_str(activePlayMsId, sizeof activePlayMsId, sm && sm->msId[0] ? sm->msId : vid);
  copy_str(activePlaySess, sizeof activePlaySess, sm ? sm->playSessionId : "");
  copy_str(activePlayMethod, sizeof activePlayMethod, sm && sm->playMethod[0] ? sm->playMethod : "DirectPlay");

  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Sessions/Playing", srv);
  jf_auth_header(hdr, sizeof hdr);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "ItemId", activePlayVid);
  cJSON_AddStringToObject(o, "MediaSourceId", activePlayMsId);
  if (activePlaySess[0]) cJSON_AddStringToObject(o, "PlaySessionId", activePlaySess);
  cJSON_AddStringToObject(o, "PlayMethod", activePlayMethod);
  cJSON_AddBoolToObject(o, "CanSeek", 1);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  net_post_hdr_t(url, body, "application/json", hdr, 8000, NULL, NULL);
  free(body);
}

void jf_report_play_paused(int paused) {
  activePlayPaused = paused ? 1 : 0;
  if (!activePlayVid[0]) return;
  send_jf_progress(activePlayVid, activePlayPosMs);
}

void jf_report_play_stopped(const char *vid, double posMs) {
  if (!activePlayVid[0]) return;
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_auth_key()) { activePlayVid[0] = 0; activePlayPosMs = 0; activePlayPaused = 0; return; }
  if (progReq) { net_cancel(progReq); progReq = 0; }

  char stopVid[SB_VID], msId[128], sess[128];
  copy_str(stopVid, sizeof stopVid, (vid && *vid) ? vid : activePlayVid);
  copy_str(msId, sizeof msId, activePlayMsId[0] ? activePlayMsId : stopVid);
  copy_str(sess, sizeof sess, activePlaySess);
  long long ticks = posMs > 0 ? (long long)(posMs * 10000.0) : 0;

  /* Clear active session immediately so subsequent save_progress() never sends a trailing Progress */
  activePlayVid[0] = 0;
  activePlayPosMs = 0;
  activePlayPaused = 0;
  copy_str(lastStopVid, sizeof lastStopVid, stopVid);
  copy_str(lastStopMsId, sizeof lastStopMsId, msId);
  copy_str(lastStopSess, sizeof lastStopSess, sess);
  lastStopTicks = ticks;
  stopPending = 1;

  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Sessions/Playing/Stopped", srv);
  jf_auth_header(hdr, sizeof hdr);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "ItemId", stopVid);
  cJSON_AddStringToObject(o, "MediaSourceId", msId);
  if (sess[0]) cJSON_AddStringToObject(o, "PlaySessionId", sess);
  cJSON_AddNumberToObject(o, "PositionTicks", (double)ticks);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  net_post_hdr_t(url, body, "application/json", hdr, 8000, on_jf_stop, NULL);
  free(body);

  if (sess[0]) jf_delete_active_encodings(sess);
}

void jf_report_play_stopped_sync(void) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_signed_in()) return;
  char vid[SB_VID] = "", msId[128] = "", sess[128] = "";
  long long ticks = 0;
  if (activePlayVid[0]) {
    copy_str(vid, sizeof vid, activePlayVid);
    copy_str(msId, sizeof msId, activePlayMsId[0] ? activePlayMsId : activePlayVid);
    copy_str(sess, sizeof sess, activePlaySess);
    ticks = activePlayPosMs > 0 ? (long long)(activePlayPosMs * 10000.0) : 0;
  } else if (stopPending && lastStopVid[0]) {
    copy_str(vid, sizeof vid, lastStopVid);
    copy_str(msId, sizeof msId, lastStopMsId[0] ? lastStopMsId : lastStopVid);
    copy_str(sess, sizeof sess, lastStopSess);
    ticks = lastStopTicks;
  } else {
    return;
  }

  if (progReq) { net_cancel(progReq); progReq = 0; }
  activePlayVid[0] = 0;
  activePlayPosMs = 0;
  activePlayPaused = 0;
  stopPending = 0;

  char url[512], hdr[512];
  snprintf(url, sizeof url, "%s/Sessions/Playing/Stopped", srv);
  jf_auth_header(hdr, sizeof hdr);

  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "ItemId", vid);
  cJSON_AddStringToObject(o, "MediaSourceId", msId);
  if (sess[0]) cJSON_AddStringToObject(o, "PlaySessionId", sess);
  cJSON_AddNumberToObject(o, "PositionTicks", (double)ticks);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);

  const char *hdrs[3] = { hdr, "Content-Type: application/json", NULL };
  net_post_sync(url, hdrs, body, strlen(body), 2000);
  free(body);
}

void lib_set_progress(const char *id, const Item *it, const char *vid, double to, double dur, int force) {
  if (!id || !*id) return;
  cJSON *l = lib_get(id);
  if (!l) l = lib_new_item(it);
  cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
  if (!s) { s = cJSON_CreateObject(); cJSON_AddItemToObject(l, "state", s); }
  if (it && !strcmp(it->id, id)) {
    const char *k[4] = { "name", "poster", "background", "logo" };
    const char *v[4] = { it->name, it->poster, it->background, it->logo };
    for (int i = 0; i < 4; i++) {
      if (v[i][0] && strcmp(js_str(l, k[i], ""), v[i])) set_str(l, k[i], v[i]);
    }
  }
  char iso[40];
  now_iso(iso, sizeof iso);
  set_num(s, "timeOffset", to);
  set_num(s, "duration", dur);
  set_str(s, "video_id", vid ? vid : "");
  set_str(s, "lastWatched", iso);
  lib_save(l);

  const char *useVid = (vid && *vid) ? vid : id;
  for (int i = 0; i < META_CAP; i++) {
    cJSON *m = metaMem[i].meta;
    if (!m) continue;
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos")) {
      if (!strcmp(js_str(v, "id", ""), useVid)) {
        set_num((cJSON *)v, "_jfPosTicks", to * 10000.0);
        break;
      }
    }
  }

  if (activePlayVid[0] && !strcmp(activePlayVid, useVid)) activePlayPosMs = to;

  int push = force || strcmp(progVid, useVid) || (SDL_GetTicks() - progPushT >= 10000);
  if (push && sb_signed_in() && activePlayVid[0] && !strcmp(activePlayVid, useVid)) {
    send_jf_progress(useVid, to);
  }
}

static void on_jf_reset_legacy(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n;
  char *tid = ud;
  fprintf(stderr, "[jf] reset userdata (legacy) HTTP %d for %s\n", st, tid ? tid : "?");
  free(tid);
}

static void on_jf_reset_ud(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n;
  char *tid = ud;
  if (st >= 200 && st < 300) {
    fprintf(stderr, "[jf] reset userdata ok (HTTP %d) for %s\n", st, tid ? tid : "?");
    free(tid);
    return;
  }
  fprintf(stderr, "[jf] reset userdata HTTP %d for %s, trying legacy route\n", st, tid ? tid : "?");
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (tid && *tid && srv[0] && uid[0] && sb_auth_key()) {
    char url[512], hdr[512];
    jf_auth_header(hdr, sizeof hdr);
    snprintf(url, sizeof url, "%s/Users/%s/Items/%s/UserData", srv, uid, tid);
    net_post_hdr_t(url, "{\"PlaybackPositionTicks\":0}", "application/json", hdr, 8000, on_jf_reset_legacy, tid);
    return;
  }
  free(tid);
}

static void on_jf_reset_stop(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n;
  char *tid = ud;
  if (st < 200 || st >= 300) {
    fprintf(stderr, "[jf] reset stopped HTTP %d for %s\n", st, tid ? tid : "?");
  }
  free(tid);
}

static void jf_push_reset_id(const char *srv, const char *uid, const char *hdr, const char *targetId) {
  if (!targetId || !*targetId) return;
  char url[512];
  snprintf(url, sizeof url, "%s/UserItems/%s/UserData?userId=%s", srv, targetId, uid);
  net_post_hdr_t(url, "{\"PlaybackPositionTicks\":0}", "application/json", hdr, 8000, on_jf_reset_ud, strdup(targetId));

  snprintf(url, sizeof url, "%s/Sessions/Playing/Stopped", srv);
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "ItemId", targetId);
  cJSON_AddStringToObject(o, "MediaSourceId", targetId);
  cJSON_AddNumberToObject(o, "PositionTicks", 0);
  char *body = cJSON_PrintUnformatted(o);
  cJSON_Delete(o);
  net_post_hdr_t(url, body, "application/json", hdr, 8000, on_jf_reset_stop, strdup(targetId));
  free(body);
}

void jf_reset_progress(const char *id, const char *vid) {
  if (!id || !*id) return;
  /* Copy both IDs before modifying lib JSON: vid often points straight into state.video_id! */
  char idBuf[SB_ID], targetBuf[SB_VID];
  copy_str(idBuf, sizeof idBuf, id);
  copy_str(targetBuf, sizeof targetBuf, (vid && *vid) ? vid : id);

  /* Cancel any in-flight/pending playback reports for this item so stale ticks never overwrite the reset */
  if (progReq && (!strcmp(progVid, idBuf) || !strcmp(progVid, targetBuf))) {
    net_cancel(progReq);
    progReq = 0;
  }
  if (activePlayVid[0] && (!strcmp(activePlayVid, idBuf) || !strcmp(activePlayVid, targetBuf))) {
    activePlayVid[0] = 0;
    activePlayPosMs = 0;
    activePlayPaused = 0;
  }
  if (stopPending && (!strcmp(lastStopVid, idBuf) || !strcmp(lastStopVid, targetBuf))) {
    stopPending = 0;
    lastStopVid[0] = 0;
    lastStopTicks = 0;
  }

  cJSON *l = lib_get(idBuf);
  if (l) {
    cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
    if (s) {
      set_num(s, "timeOffset", 0);
      set_num(s, "duration", 0);
      set_str(s, "video_id", "");
    }
    lib_save(l);
  }
  if (strcmp(targetBuf, idBuf)) {
    cJSON *lt = lib_get(targetBuf);
    if (lt) {
      cJSON *s = cJSON_GetObjectItemCaseSensitive(lt, "state");
      if (s) {
        set_num(s, "timeOffset", 0);
        set_num(s, "duration", 0);
        set_str(s, "video_id", "");
      }
      lib_save(lt);
    }
  }
  store_writes_wait();
  store_flush();

  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  char hdr[512] = "";
  int canPush = srv[0] && uid[0] && sb_auth_key();
  if (canPush) jf_auth_header(hdr, sizeof hdr);

  int sameId = !strcmp(targetBuf, idBuf);
  int pushedTarget = 0;
  for (int i = 0; i < META_CAP; i++) {
    cJSON *m = metaMem[i].meta;
    if (!m) continue;
    int matchMeta = !strcmp(js_str(m, "id", ""), idBuf);
    if (matchMeta) set_num(m, "_jfPosTicks", 0);
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos")) {
      const char *eid = js_str(v, "id", "");
      if (!*eid) continue;
      if (!strcmp(eid, targetBuf)) {
        set_num((cJSON *)v, "_jfPosTicks", 0);
        if (canPush && !pushedTarget) {
          jf_push_reset_id(srv, uid, hdr, targetBuf);
          pushedTarget = 1;
        }
      } else if (matchMeta && sameId && js_num(v, "_jfPosTicks", 0) > 0) {
        set_num((cJSON *)v, "_jfPosTicks", 0);
        if (canPush) jf_push_reset_id(srv, uid, hdr, eid);
      }
    }
  }

  if (canPush && !pushedTarget) {
    jf_push_reset_id(srv, uid, hdr, targetBuf);
  }
}

/* Watched state helpers (driven by Jellyfin _jfPlayed + local lib state) */
static int cmp_vid_key(const void *a, const void *b) {
  const double *x = a, *y = b;
  if (x[0] != y[0]) return x[0] < y[0] ? -1 : 1;
  if (x[1] != y[1]) return x[1] < y[1] ? -1 : 1;
  return x[2] < y[2] ? -1 : x[2] > y[2] ? 1 : 0;
}

static int ordered_ids(const cJSON *videos, char ids[][80], int max) {
  int n = 0, cap = cJSON_GetArraySize(videos);
  if (cap > max) cap = max;
  if (cap <= 0) return 0;
  double (*keys)[3] = malloc((size_t)cap * sizeof *keys);
  double (*tmp)[3] = malloc((size_t)cap * sizeof *tmp);
  const cJSON **ptr = malloc((size_t)cap * sizeof *ptr);
  if (!keys || !tmp || !ptr) { free(keys); free(tmp); free(ptr); return 0; }
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    if (n >= cap) break;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(v, "season");
    const cJSON *e = cJSON_GetObjectItemCaseSensitive(v, "episode");
    int both = cJSON_IsNumber(s) && cJSON_IsNumber(e);
    keys[n][0] = both ? s->valuedouble : -1e18;
    keys[n][1] = both ? e->valuedouble : -1e18;
    keys[n][2] = n;
    ptr[n] = v;
    n++;
  }
  memcpy(tmp, keys, (size_t)n * sizeof *tmp);
  qsort(tmp, (size_t)n, sizeof tmp[0], cmp_vid_key);
  for (int i = 0; i < n; i++) copy_str(ids[i], 80, js_str(ptr[(int)tmp[i][2]], "id", ""));
  free(keys); free(tmp); free(ptr);
  return n;
}

void lib_ep_watched_map(const cJSON *lit, const cJSON *videos, int *flags) {
  int n = cJSON_GetArraySize(videos);
  if (n > WATCH_MAX) n = WATCH_MAX;
  for (int i = 0; i < n; i++) flags[i] = 0;
  const cJSON *we = js_arr(js_obj(lit, "state"), "watchedEpisodes");
  int k = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    if (k >= n) break;
    int w = js_bool(v, "_jfPlayed", 0);
    if (!w && we) {
      const char *vid = js_str(v, "id", "");
      const cJSON *e;
      cJSON_ArrayForEach(e, we) {
        if (cJSON_IsString(e) && !strcmp(e->valuestring, vid)) { w = 1; break; }
      }
    }
    flags[k++] = w;
  }
}

int lib_ep_rank(const cJSON *videos, const char *vid, int *season) {
  if (season) *season = -1;
  if (!videos || !vid || !*vid) return -1;
  static char ids[WATCH_MAX][80];
  int nid = ordered_ids(videos, ids, WATCH_MAX), at = -1;
  for (int i = 0; i < nid; i++) if (!strcmp(ids[i], vid)) { at = i; break; }
  if (at >= 0 && season) {
    const cJSON *v;
    cJSON_ArrayForEach(v, videos) {
      if (!strcmp(js_str(v, "id", ""), vid)) {
        const cJSON *se = cJSON_GetObjectItemCaseSensitive(v, "season");
        *season = cJSON_IsNumber(se) ? (int)se->valuedouble : -1;
        break;
      }
    }
  }
  return at;
}

static void mark_ep_json(const cJSON *videos, const char *vid, int on) {
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    if (!strcmp(js_str(v, "id", ""), vid)) {
      set_bool((cJSON *)v, "_jfPlayed", on);
      if (on) set_num((cJSON *)v, "_jfPosTicks", 0);
    }
  }
}

void lib_set_eps_watched(cJSON *lit, const cJSON *videos, const char **epIds, int n, int on) {
  for (int i = 0; i < n; i++) {
    if (videos) mark_ep_json(videos, epIds[i], on);
    jf_played_push(epIds[i], on);
  }
  if (lit) lib_save(lit);
  else libVer++;
}

int lib_unwatch_after(cJSON *lit, const cJSON *videos, const char *vid) {
  static char ids[WATCH_MAX][80];
  int nid = ordered_ids(videos, ids, WATCH_MAX), r0 = -1;
  for (int i = 0; i < nid; i++) if (!strcmp(ids[i], vid)) { r0 = i; break; }
  if (r0 < 0) return 0;
  static const char *off[WATCH_MAX];
  int cnt = 0;
  for (int i = r0 + 1; i < nid && cnt < WATCH_MAX; i++) off[cnt++] = ids[i];
  if (cnt) lib_set_eps_watched(lit, videos, off, cnt, 0);
  return cnt;
}

int lib_mark_through(cJSON *lit, const cJSON *videos, const char *vid) {
  static char ids[WATCH_MAX][80];
  int nid = ordered_ids(videos, ids, WATCH_MAX), r0 = -1;
  for (int i = 0; i < nid; i++) if (!strcmp(ids[i], vid)) { r0 = i; break; }
  if (r0 < 0) return 0;
  static const char *on[WATCH_MAX];
  int n = 0;
  for (int i = 0; i <= r0 && n < WATCH_MAX; i++) on[n++] = ids[i];
  if (n) lib_set_eps_watched(lit, videos, on, n, 1);
  return n;
}

int lib_caught_up(cJSON *lit, const cJSON *videos, const char *vid) {
  (void)lit; (void)videos; (void)vid;
  return 0;
}

void lib_set_movie_watched(cJSON *lit, int on) {
  if (!lit) return;
  cJSON *s = cJSON_GetObjectItemCaseSensitive(lit, "state");
  if (!s) { s = cJSON_CreateObject(); cJSON_AddItemToObject(lit, "state", s); }
  set_num(s, "timesWatched", on ? 1 : 0);
  if (on) {
    char iso[40];
    now_iso(iso, sizeof iso);
    set_str(s, "lastWatched", iso);
    set_num(s, "timeOffset", 0);
  }
  const char *id = js_str(lit, "_id", "");
  if (*id) {
    cJSON *m = sb_meta_cached("movie", id);
    if (m) set_bool(m, "_jfPlayed", on);
    jf_played_push(id, on);
  }
  lib_save(lit);
}

int lib_movie_watched(const cJSON *l) {
  const cJSON *s = js_obj(l, "state");
  if (s && js_num(s, "timesWatched", 0) > 0) return 1;
  const char *id = js_str(l, "_id", "");
  const cJSON *m = *id ? sb_meta_cached("movie", id) : NULL;
  return m ? js_bool(m, "_jfPlayed", 0) : 0;
}

int lib_series_watched(const cJSON *l, const cJSON *videos) {
  (void)l;
  if (!videos || !cJSON_GetArraySize(videos)) return 0;
  int n = 0;
  const cJSON *v;
  cJSON_ArrayForEach(v, videos) {
    const cJSON *se = cJSON_GetObjectItemCaseSensitive(v, "season");
    if (cJSON_IsNumber(se) && se->valuedouble == 0) continue;
    n++;
    if (!js_bool(v, "_jfPlayed", 0)) return 0;
  }
  return n > 0;
}

int lib_item_watched(const Item *it) {
  if (!it || !it->id[0]) return 0;
  if (!strcmp(it->type, "series")) {
    cJSON *m = sb_meta_cached("series", it->id);
    return m ? lib_series_watched(lib_get(it->id), js_arr(m, "videos")) : 0;
  }
  cJSON *l = lib_get(it->id);
  if (l && lib_movie_watched(l)) return 1;
  cJSON *m = sb_meta_cached("movie", it->id);
  return m ? js_bool(m, "_jfPlayed", 0) : 0;
}

static int ep_item(const Item *it) {
  return it && strcmp(it->type, "movie") && strcmp(it->type, "other") &&
         it->videoId[0] && strcmp(it->videoId, it->id);
}

int lib_is_marked_watched(const Item *it) {
  if (!it || !it->id[0]) return 0;
  if (ep_item(it)) {
    cJSON *m = sb_meta_cached("series", it->id);
    const cJSON *v;
    cJSON_ArrayForEach(v, js_arr(m, "videos")) {
      if (!strcmp(js_str(v, "id", ""), it->videoId)) return js_bool(v, "_jfPlayed", 0);
    }
    return 0;
  }
  return lib_item_watched(it);
}

void lib_set_watched(const Item *it, const cJSON *videos, int on) {
  if (!it || !it->id[0]) return;
  cJSON *l = lib_get(it->id);
  if (!l) l = lib_new_item(it);
  if (ep_item(it)) {
    if (videos) mark_ep_json(videos, it->videoId, on);
    jf_played_push(it->videoId, on);
    if (on) {
      cJSON *s = cJSON_GetObjectItemCaseSensitive(l, "state");
      if (s && !strcmp(js_str(s, "video_id", ""), it->videoId)) {
        set_num(s, "timeOffset", 0);
        set_num(s, "duration", 0);
      }
    }
    lib_save(l);
    return;
  }
  if (!strcmp(it->type, "series")) {
    const cJSON *vids = videos ? videos : js_arr(sb_meta_cached("series", it->id), "videos");
    const cJSON *v;
    cJSON_ArrayForEach(v, vids) mark_ep_json(vids, js_str(v, "id", ""), on);
    jf_played_push(it->id, on);
    lib_save(l);
    return;
  }
  lib_set_movie_watched(l, on);
}

void lib_episode_watched(const Item *it, const cJSON *videos) {
  lib_set_watched(it, videos, 1);
}

void lib_toggle_watched(const Item *it, const cJSON *videos) {
  lib_set_watched(it, videos, !lib_is_marked_watched(it));
}

unsigned sb_lib_sync_age(void) {
  return libSyncT ? SDL_GetTicks() - libSyncT : 0xffffffffu;
}

typedef struct {
  void (*cb)(int, void *);
  void *ud;
  int pending;
  int favOk;
  int resOk;
  cJSON *resItems;
  cJSON *favItems;
} LibPull;

static void finish_lib_pull(LibPull *p) {
  if (--p->pending > 0) return;

  if (!p->favOk && !p->resOk) {
    libSyncing = 0;
    if (p->cb) p->cb(0, p->ud);
    cJSON_Delete(p->resItems);
    cJSON_Delete(p->favItems);
    free(p);
    return;
  }

  cJSON *oldLib = store_node("lib");
  cJSON *lib = cJSON_CreateObject();
  const cJSON *x;

  if (!p->favOk && cJSON_IsObject(oldLib)) {
    cJSON_ArrayForEach(x, oldLib) {
      if (x->string && (js_bool(x, "_jfFav", 0) || !js_bool(x, "temp", 0))) {
        cJSON_AddItemToObject(lib, x->string, cJSON_Duplicate(x, 1));
      }
    }
  }

  if (p->favOk && p->favItems) {
    cJSON_ArrayForEach(x, p->favItems) {
      Item it;
      jf_item_to_sb(x, &it);
      if (!it.id[0]) continue;
      cJSON *o = cJSON_CreateObject();
      cJSON_AddStringToObject(o, "_id", it.id);
      cJSON_AddStringToObject(o, "name", it.name);
      cJSON_AddStringToObject(o, "type", it.type);
      cJSON_AddStringToObject(o, "poster", it.poster);
      cJSON_AddStringToObject(o, "posterShape", "poster");
      cJSON_AddStringToObject(o, "background", it.background);
      cJSON_AddStringToObject(o, "logo", it.logo);
      int yr = (int)js_num(x, "ProductionYear", 0);
      char ys[16] = "";
      if (yr > 0) snprintf(ys, sizeof ys, "%d", yr);
      cJSON_AddStringToObject(o, "year", ys);
      cJSON_AddBoolToObject(o, "removed", 0);
      cJSON_AddBoolToObject(o, "temp", 0);
      cJSON_AddBoolToObject(o, "_jfFav", 1);
      const cJSON *ud = js_obj(x, "UserData");
      char iso[40];
      now_iso(iso, sizeof iso);
      cJSON_AddStringToObject(o, "_ctime", iso);
      cJSON_AddStringToObject(o, "_mtime", iso);
      cJSON *s = cJSON_CreateObject();
      cJSON_AddStringToObject(s, "lastWatched", js_str(ud, "LastPlayedDate", iso));
      cJSON_AddNumberToObject(s, "timesWatched", (ud && js_bool(ud, "Played", 0)) ? 1 : 0);
      double dur = js_num(x, "RunTimeTicks", 0) / 10000.0;
      double pos = ud ? js_num(ud, "PlaybackPositionTicks", 0) / 10000.0 : 0;
      cJSON_AddNumberToObject(s, "timeOffset", pos);
      cJSON_AddNumberToObject(s, "duration", dur);
      cJSON_AddStringToObject(s, "video_id", it.videoId);
      cJSON_AddItemToObject(o, "state", s);
      cJSON_AddItemToObject(lib, it.id, o);
    }
  }

  if (!p->resOk && cJSON_IsObject(oldLib)) {
    cJSON_ArrayForEach(x, oldLib) {
      if (!x->string) continue;
      const cJSON *os = js_obj(x, "state");
      double pos = os ? js_num(os, "timeOffset", 0) : 0;
      if (!(pos > 0)) continue;
      cJSON *cur = cJSON_GetObjectItemCaseSensitive(lib, x->string);
      if (!cur) {
        cJSON_AddItemToObject(lib, x->string, cJSON_Duplicate(x, 1));
      } else {
        cJSON *cs = cJSON_GetObjectItemCaseSensitive(cur, "state");
        if (cs && js_num(cs, "timeOffset", 0) <= 0) {
          set_str(cs, "lastWatched", js_str(os, "lastWatched", js_str(cur, "_mtime", "")));
          set_num(cs, "timeOffset", pos);
          set_num(cs, "duration", js_num(os, "duration", 0));
          set_str(cs, "video_id", js_str(os, "video_id", ""));
        }
      }
    }
  }

  if (p->resOk && p->resItems) {
    cJSON_ArrayForEach(x, p->resItems) {
      Item it;
      jf_item_to_sb(x, &it);
      if (!it.id[0]) continue;
      const cJSON *ud = js_obj(x, "UserData");
      double dur = js_num(x, "RunTimeTicks", 0) / 10000.0;
      double pos = ud ? js_num(ud, "PlaybackPositionTicks", 0) / 10000.0 : 0;
      if (!(pos > 0 && dur > 0)) continue;

      cJSON *o = cJSON_GetObjectItemCaseSensitive(lib, it.id);
      if (!o) {
        o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "_id", it.id);
        cJSON_AddStringToObject(o, "name", it.name);
        cJSON_AddStringToObject(o, "type", it.type);
        cJSON_AddStringToObject(o, "poster", it.poster);
        cJSON_AddStringToObject(o, "posterShape", "poster");
        cJSON_AddStringToObject(o, "background", it.background);
        cJSON_AddStringToObject(o, "logo", it.logo);
        cJSON_AddStringToObject(o, "year", "");
        cJSON_AddBoolToObject(o, "removed", 1);
        cJSON_AddBoolToObject(o, "temp", 1);
        char iso[40];
        now_iso(iso, sizeof iso);
        cJSON_AddStringToObject(o, "_ctime", iso);
        cJSON_AddStringToObject(o, "_mtime", iso);
        cJSON *s = cJSON_CreateObject();
        cJSON_AddItemToObject(o, "state", s);
        cJSON_AddItemToObject(lib, it.id, o);
      }
      cJSON *s = cJSON_GetObjectItemCaseSensitive(o, "state");
      set_str(s, "lastWatched", js_str(ud, "LastPlayedDate", js_str(o, "_mtime", "")));
      set_num(s, "timeOffset", pos);
      set_num(s, "duration", dur);
      set_str(s, "video_id", it.videoId);
    }
  }

  store_set_node("lib", lib);
  store_flush();
  libVer++;
  libSyncing = 0;
  if (p->cb) p->cb(1, p->ud);
  cJSON_Delete(p->resItems);
  cJSON_Delete(p->favItems);
  free(p);
}

static void on_jf_resume(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  LibPull *p = ud;
  if (st >= 200 && st < 300) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items");
    if (items) {
      p->resOk = 1;
      p->resItems = cJSON_Duplicate(items, 1);
    }
    net_json_free(j);
  }
  finish_lib_pull(p);
}

static void on_jf_favs(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  LibPull *p = ud;
  if (st >= 200 && st < 300) {
    cJSON *j = net_json(b);
    const cJSON *items = js_arr(j, "Items");
    if (items) {
      p->favOk = 1;
      p->favItems = cJSON_Duplicate(items, 1);
    }
    net_json_free(j);
  }
  finish_lib_pull(p);
}

void sb_pull_library(void (*cb)(int changed, void *ud), void *ud) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !sb_auth_key() || libSyncing) {
    if (cb) cb(0, ud);
    return;
  }
  libSyncing = 1;
  libSyncT = SDL_GetTicks() | 1;

  LibPull *p = calloc(1, sizeof *p);
  p->cb = cb;
  p->ud = ud;
  p->pending = 2;

  char url[768], hdr[512];
  jf_auth_header(hdr, sizeof hdr);
  const char *fields = "Overview,Genres,ProductionYear,CommunityRating,RunTimeTicks,UserData,ImageTags,BackdropImageTags";

  snprintf(url, sizeof url,
           "%s/Users/%s/Items/Resume?Limit=24&Recursive=true&MediaTypes=Video&Fields=%s",
           srv, uid, fields);
  net_get_hdr(url, hdr, on_jf_resume, p);

  snprintf(url, sizeof url,
           "%s/Users/%s/Items?Filters=IsFavorite&Recursive=true&IncludeItemTypes=Movie,Series,Video,MusicVideo&Limit=200&Fields=%s",
           srv, uid, fields);
  net_get_hdr(url, hdr, on_jf_favs, p);
}

/* ---- streams & PlaybackInfo --------------------------------------------------------------- */
int sb_magnet_url(const char *m, char *out, size_t cap) {
  (void)m;
  if (cap) out[0] = 0;
  return 0;
}

int sb_stream_subs(const Stream *s, SubEntry **out) {
  *out = NULL;
  if (!s) return 0;
  const StreamMeta *sm = find_stream_meta(s->url);
  if (!sm || !sm->nsubs) return 0;
  *out = malloc((size_t)sm->nsubs * sizeof **out);
  if (!*out) return 0;
  memcpy(*out, sm->subs, (size_t)sm->nsubs * sizeof **out);
  return sm->nsubs;
}

void sb_stream_info(const Stream *s, char *out, size_t cap) {
  snprintf(out, cap, "%s %s %s",
           s->name[0] ? s->name : s->addon, s->title, s->filename);
  for (char *p = out; *p; p++) {
    if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
  }
}

int sb_resume_stream(const char *id, const char *vid, Stream *out) {
  (void)id; (void)vid; (void)out;
  return 0;
}

void sb_remember_stream(const char *id, const char *vid, const Stream *s) {
  (void)id; (void)vid; (void)s;
}

int sb_stream_addons(const char *type, const char *vid, char (*names)[96], int max) {
  (void)type; (void)vid;
  if (max > 0) copy_str(names[0], 96, "Jellyfin");
  return max > 0 ? 1 : 0;
}

typedef struct {
  unsigned tok;
  char vid[SB_VID];
  StreamPartCb part;
  StreamDoneCb done;
  StreamAnsCb ans;
  void *ud;
  Stream *items;
  int count;
  int cap;
  int forceTranscode;
} JfStreamReq;

static unsigned streamTok;
static cJSON *build_webos_device_profile(int forceTranscode);

static void record_stream_meta(const char *url, const char *msId, const char *sessId,
                               const char *method, const char *container, const char *vcodec, double bitrate,
                               const SubEntry *subs, int nsubs,
                               const JfAudioTrack *audio, int naudio, int curAudioIdx) {
  StreamMeta *sm = &streamMetas[streamMetaAt++ % PSESS_MAX];
  free(sm->subs);
  memset(sm, 0, sizeof *sm);
  copy_str(sm->url, sizeof sm->url, url);
  copy_str(sm->msId, sizeof sm->msId, msId);
  copy_str(sm->playSessionId, sizeof sm->playSessionId, sessId);
  copy_str(sm->playMethod, sizeof sm->playMethod, method);
  copy_str(sm->container, sizeof sm->container, container);
  copy_str(sm->vcodec, sizeof sm->vcodec, vcodec);
  sm->bitrate = bitrate;
  if (subs && nsubs > 0) {
    sm->subs = malloc((size_t)nsubs * sizeof *sm->subs);
    if (sm->subs) {
      memcpy(sm->subs, subs, (size_t)nsubs * sizeof *sm->subs);
      sm->nsubs = nsubs;
    }
  }
  if (audio && naudio > 0) {
    int n = naudio > 16 ? 16 : naudio;
    memcpy(sm->audio, audio, (size_t)n * sizeof *sm->audio);
    sm->naudio = n;
  }
  sm->curAudioIdx = curAudioIdx;
}

int jf_stream_play_info(const char *streamUrl, JfPlayInfo *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  const StreamMeta *sm = find_stream_meta(streamUrl);
  if (!sm) return 0;
  copy_str(out->playMethod, sizeof out->playMethod, sm->playMethod);
  copy_str(out->container, sizeof out->container, sm->container);
  copy_str(out->vcodec, sizeof out->vcodec, sm->vcodec);
  out->bitrate = sm->bitrate;
  return 1;
}

int jf_stream_audio_tracks(const char *streamUrl, JfAudioTrack *out, int max, int *curIdx) {
  if (curIdx) *curIdx = -1;
  const StreamMeta *sm = find_stream_meta(streamUrl);
  if (!sm || sm->naudio <= 0) return 0;
  if (curIdx) *curIdx = sm->curAudioIdx;
  int n = sm->naudio < max ? sm->naudio : max;
  if (out && n > 0) memcpy(out, sm->audio, (size_t)n * sizeof *out);
  return n;
}

int jf_hls_switch_audio(const char *hlsUrl, int audioStreamIndex, char *outUrl, size_t cap) {
  const StreamMeta *sm = find_stream_meta(hlsUrl);
  if (!sm || !hlsUrl || !strstr(hlsUrl, ".m3u8") || !cap) return 0;

  /* Find existing AudioStreamIndex= parameter (case-insensitive) and replace or append */
  const char *hit = NULL;
  for (const char *p = hlsUrl; *p; p++) {
    if ((p == hlsUrl || p[-1] == '?' || p[-1] == '&') && !strncasecmp(p, "AudioStreamIndex=", 17)) {
      hit = p;
      break;
    }
  }
  if (hit) {
    size_t pre = (size_t)(hit - hlsUrl);
    const char *valEnd = hit + 17;
    while (*valEnd && *valEnd != '&') valEnd++;
    snprintf(outUrl, cap, "%.*sAudioStreamIndex=%d%s", (int)pre, hlsUrl, audioStreamIndex, valEnd);
  } else {
    snprintf(outUrl, cap, "%s%sAudioStreamIndex=%d", hlsUrl, strchr(hlsUrl, '?') ? "&" : "?", audioStreamIndex);
  }

  /* Copy sm fields before calling record_stream_meta in case the ring buffer overwrites sm */
  char msId[128], sessId[128], method[32], container[24], vcodec[32];
  copy_str(msId, sizeof msId, sm->msId);
  copy_str(sessId, sizeof sessId, sm->playSessionId);
  copy_str(method, sizeof method, sm->playMethod);
  copy_str(container, sizeof container, sm->container);
  copy_str(vcodec, sizeof vcodec, sm->vcodec);
  double bitrate = sm->bitrate;
  JfAudioTrack audio[16];
  int naudio = sm->naudio;
  if (naudio > 0) memcpy(audio, sm->audio, (size_t)naudio * sizeof audio[0]);
  int nsubs = sm->nsubs;
  SubEntry *subs = NULL;
  if (nsubs > 0 && sm->subs) {
    subs = malloc((size_t)nsubs * sizeof *subs);
    if (subs) memcpy(subs, sm->subs, (size_t)nsubs * sizeof *subs);
    else nsubs = 0;
  }
  record_stream_meta(outUrl, msId, sessId, method, container, vcodec, bitrate, subs, nsubs, audio, naudio, audioStreamIndex);
  free(subs);
  return 1;
}

static void append_api_key(const char *server, const char *relOrAbs, const char *tok, char *out, size_t cap) {
  char full[SB_URL_MAX];
  if (!strncmp(relOrAbs, "http://", 7) || !strncmp(relOrAbs, "https://", 8))
    copy_str(full, sizeof full, relOrAbs);
  else
    snprintf(full, sizeof full, "%s%s%s", server, relOrAbs[0] == '/' ? "" : "/", relOrAbs);

  if (strstr(full, "api_key=") || strstr(full, "ApiKey=")) {
    copy_str(out, cap, full);
  } else {
    snprintf(out, cap, "%s%sapi_key=%s", full, strchr(full, '?') ? "&" : "?", tok ? tok : "");
  }
}

static int is_jf_remux(const cJSON *ms, const char *transUrl) {
  if (js_bool(ms, "SupportsDirectStream", 0)) return 1;
  if (!transUrl || !strstr(transUrl, "TranscodeReasons=")) return 0;
  static const char *const REENCODE[] = {
    "VideoCodecNotSupported", "AudioCodecNotSupported",
    "VideoBitrateNotSupported", "VideoLevelNotSupported",
    "VideoProfileNotSupported", "VideoBitDepthNotSupported",
    "AudioBitrateNotSupported", "AudioChannelsNotSupported"
  };
  for (size_t i = 0; i < sizeof REENCODE / sizeof *REENCODE; i++) {
    if (strstr(transUrl, REENCODE[i])) return 0;
  }
  return 1;
}

static int extract_ms_info(const cJSON *ms, const char *srv, const char *tok,
                           char *vcodec, size_t vcap, char *acodec, size_t acap,
                           char *resTag, size_t rcap, SubEntry *subs, int maxSubs,
                           JfAudioTrack *auds, int maxAuds, int *nauds) {
  if (vcap) vcodec[0] = 0;
  if (acap) acodec[0] = 0;
  if (rcap) resTag[0] = 0;
  if (nauds) *nauds = 0;
  int nsubs = 0;
  const cJSON *mstreams = js_arr(ms, "MediaStreams"), *stObj;
  if (!mstreams) return 0;
  cJSON_ArrayForEach(stObj, mstreams) {
    const char *stype = js_str(stObj, "Type", "");
    if (!strcmp(stype, "Video") && vcap && !vcodec[0]) {
      copy_str(vcodec, vcap, js_str(stObj, "Codec", ""));
      int h = (int)js_num(stObj, "Height", 0);
      if (rcap) {
        if (h >= 2000) copy_str(resTag, rcap, "2160p");
        else if (h >= 1400) copy_str(resTag, rcap, "1440p");
        else if (h >= 1000) copy_str(resTag, rcap, "1080p");
        else if (h >= 700) copy_str(resTag, rcap, "720p");
        else if (h > 0) snprintf(resTag, rcap, "%dp", h);
      }
    } else if (!strcmp(stype, "Audio")) {
      if (acap && !acodec[0]) copy_str(acodec, acap, js_str(stObj, "Codec", ""));
      if (auds && nauds && *nauds < maxAuds) {
        JfAudioTrack *at = &auds[(*nauds)++];
        memset(at, 0, sizeof *at);
        at->idx = (int)js_num(stObj, "Index", -1);
        copy_str(at->lang, sizeof at->lang, js_str(stObj, "Language", ""));
        copy_str(at->name, sizeof at->name, js_str(stObj, "DisplayTitle", js_str(stObj, "Title", "")));
        copy_str(at->codec, sizeof at->codec, js_str(stObj, "Codec", ""));
        at->channels = (int)js_num(stObj, "Channels", 0);
        at->isDefault = js_bool(stObj, "IsDefault", 0);
      }
    } else if (!strcmp(stype, "Subtitle") && subs && nsubs < maxSubs) {
      const char *du = js_str(stObj, "DeliveryUrl", "");
      if (*du) {
        SubEntry *se = &subs[nsubs++];
        memset(se, 0, sizeof *se);
        append_api_key(srv, du, tok, se->url, sizeof se->url);
        copy_str(se->lang, sizeof se->lang, js_str(stObj, "Language", "und"));
        copy_str(se->label, sizeof se->label, js_str(stObj, "DisplayTitle", js_str(stObj, "Title", se->lang)));
        copy_str(se->name, sizeof se->name, se->label);
        copy_str(se->addon, sizeof se->addon, "Jellyfin");
        se->forced = js_bool(stObj, "IsForced", 0);
        se->from = SUB_STREAM;
        se->n = nsubs;
      }
    }
  }
  return nsubs;
}

static int parse_hls_audio_idx(const char *url, const JfAudioTrack *auds, int nauds) {
  if (url) {
    for (const char *p = url; *p; p++) {
      if ((p == url || p[-1] == '?' || p[-1] == '&') && !strncasecmp(p, "AudioStreamIndex=", 17)) {
        return atoi(p + 17);
      }
    }
  }
  for (int i = 0; i < nauds; i++) {
    if (auds[i].isDefault) return auds[i].idx;
  }
  return nauds > 0 ? auds[0].idx : -1;
}

static Stream *grow_stream_item(Stream **items, int *count, int *cap) {
  if (*count >= *cap) {
    int ncap = *cap > 0 ? *cap * 2 : 4;
    Stream *ni = realloc(*items, (size_t)ncap * sizeof *ni);
    if (!ni) return NULL;
    *items = ni;
    *cap = ncap;
  }
  Stream *s = &(*items)[(*count)++];
  memset(s, 0, sizeof *s);
  return s;
}

static void append_jf_hls_stream(Stream **items, int *count, int *cap,
                                 const cJSON *ms, const char *msId, const char *msName,
                                 const char *resTag, const char *vcodec, const char *acodec,
                                 const char *sessId, const char *transUrl,
                                 const SubEntry *subs, int nsubs,
                                 const JfAudioTrack *auds, int nauds) {
  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();
  Stream *s = grow_stream_item(items, count, cap);
  if (!s) return;
  int remux = is_jf_remux(ms, transUrl);
  append_api_key(srv, transUrl, tok, s->url, sizeof s->url);
  copy_str(s->addon, sizeof s->addon, "Jellyfin");
  copy_str(s->name, sizeof s->name, remux ? "Remux (HLS)" : "Transcode (HLS)");
  snprintf(s->title, sizeof s->title, "%s%s%s%s%s%s%s \xc2\xb7 %s",
           msName[0] ? msName : "Stream",
           resTag[0] ? " \xc2\xb7 " : "", resTag,
           vcodec[0] ? " \xc2\xb7 " : "", vcodec,
           acodec[0] ? " \xc2\xb7 " : "", acodec,
           remux ? "HLS (no re-encode)" : "HLS Transcode");
  s->nsubs = nsubs;
  int curAud = parse_hls_audio_idx(s->url, auds, nauds);
  record_stream_meta(s->url, msId, sessId, remux ? "DirectStream" : "Transcode",
                     "ts (HLS)", vcodec, js_num(ms, "Bitrate", 0),
                     subs, nsubs, auds, nauds, curAud);
}

static void append_jf_transcode_options(Stream **items, int *count, int *cap,
                                        const cJSON *ms, const char *vid, const char *msId, const char *msName,
                                        const char *sessId, const char *transUrl,
                                        const SubEntry *subs, int nsubs,
                                        const JfAudioTrack *auds, int nauds) {
  static const struct { const char *name; int totalBps; int vBps; int maxW; const char *res; } TIERS[] = {
    { "Transcode \xc2\xb7 20 Mbps", 20000000, 19616000, 3840, "4K / 1080p" },
    { "Transcode \xc2\xb7 10 Mbps", 10000000,  9616000, 1920, "1080p" },
    { "Transcode \xc2\xb7 8 Mbps",   8000000,  7616000, 1920, "1080p" },
    { "Transcode \xc2\xb7 4 Mbps",   4000000,  3616000, 1280, "720p" },
    { "Transcode \xc2\xb7 2 Mbps",   2000000,  1616000,  854, "480p" },
  };
  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();
  const char *dev = jf_device_id();
  if (!srv[0] || !vid || !*vid || !tok || !*tok) return;

  double srcBps = js_num(ms, "Bitrate", 0);
  int defAud = parse_hls_audio_idx(transUrl, auds, nauds);
  char audParam[40] = "";
  if (defAud >= 0) snprintf(audParam, sizeof audParam, "&AudioStreamIndex=%d", defAud);
  char sessParam[128] = "";
  if (sessId && *sessId) snprintf(sessParam, sizeof sessParam, "&PlaySessionId=%s", sessId);

  for (size_t i = 0; i < sizeof TIERS / sizeof *TIERS; i++) {
    /* Only offer bitrate tiers meaningfully lower than the source file's bitrate */
    if (srcBps > 0 && srcBps <= TIERS[i].totalBps * 1.1) continue;
    Stream *s = grow_stream_item(items, count, cap);
    if (!s) return;
    snprintf(s->url, sizeof s->url,
             "%s/Videos/%s/master.m3u8?DeviceId=%s&MediaSourceId=%s&VideoCodec=h264&AudioCodec=ac3,eac3,aac,mp3"
             "&VideoBitrate=%d&AudioBitrate=384000&MaxStreamingBitrate=%d&MaxWidth=%d"
             "&TranscodingMaxAudioChannels=6&SegmentContainer=ts&MinSegments=1&BreakOnNonKeyFrames=True"
             "%s%s&api_key=%s",
             srv, vid, dev, msId,
             TIERS[i].vBps, TIERS[i].totalBps, TIERS[i].maxW,
             audParam, sessParam, tok);
    copy_str(s->addon, sizeof s->addon, "Jellyfin");
    copy_str(s->name, sizeof s->name, TIERS[i].name);
    snprintf(s->title, sizeof s->title, "%s \xc2\xb7 %s \xc2\xb7 h264 \xc2\xb7 HLS Transcode",
             msName[0] ? msName : "Stream", TIERS[i].res);
    s->nsubs = nsubs;
    record_stream_meta(s->url, msId, sessId, "Transcode",
                       "ts (HLS)", "h264", TIERS[i].totalBps,
                       subs, nsubs, auds, nauds, defAud);
  }
}

static void finish_stream_req(JfStreamReq *r) {
  if (r->count > 0 && r->part) {
    StreamGroup g;
    copy_str(g.name, sizeof g.name, "Jellyfin");
    g.items = r->items;
    g.n = r->count;
    r->part(&g, 0, r->ud);
  } else {
    free(r->items);
  }
  if (r->ans) r->ans(0, 1, r->ud);
  if (r->done) r->done(r->count, r->ud);
  free(r);
}

static void on_jf_hls_fallback(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  JfStreamReq *r = ud;
  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();

  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  const char *sessId = js_str(j, "PlaySessionId", "");
  const cJSON *sources = js_arr(j, "MediaSources"), *ms;

  if (sources) {
    cJSON_ArrayForEach(ms, sources) {
      const char *msId = js_str(ms, "Id", r->vid);
      const char *msName = js_str(ms, "Name", "");
      const char *transUrl = js_str(ms, "TranscodingUrl", "");
      if (!transUrl[0]) continue;

      char vcodec[32], acodec[32], resTag[16];
      SubEntry subs[32];
      JfAudioTrack auds[16];
      int nauds = 0;
      int nsubs = extract_ms_info(ms, srv, tok, vcodec, sizeof vcodec, acodec, sizeof acodec,
                                  resTag, sizeof resTag, subs, 32, auds, 16, &nauds);
      append_jf_hls_stream(&r->items, &r->count, &r->cap,
                           ms, msId, msName, resTag, vcodec, acodec,
                           sessId, transUrl, subs, nsubs, auds, nauds);
      append_jf_transcode_options(&r->items, &r->count, &r->cap,
                                  ms, r->vid, msId, msName, sessId, transUrl,
                                  subs, nsubs, auds, nauds);
    }
  }

  net_json_free(j);
  finish_stream_req(r);
}

static void on_jf_playback_info(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  JfStreamReq *r = ud;
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  const char *tok = sb_auth_key();
  const char *dev = jf_device_id();

  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  const char *sessId = js_str(j, "PlaySessionId", "");
  const cJSON *sources = js_arr(j, "MediaSources"), *ms;
  int nsrc = sources ? cJSON_GetArraySize(sources) : 0;

  r->cap = nsrc * 2 + 2;
  r->items = calloc((size_t)r->cap, sizeof(Stream));
  r->count = 0;
  int needHls = 0;

  if (sources) {
    cJSON_ArrayForEach(ms, sources) {
      const char *msId = js_str(ms, "Id", r->vid);
      const char *msName = js_str(ms, "Name", "");
      const char *cont = js_str(ms, "Container", "");
      double sz = js_num(ms, "Size", 0);
      int canDirect = js_bool(ms, "SupportsDirectPlay", 0);
      const char *transUrl = js_str(ms, "TranscodingUrl", "");

      char vcodec[32], acodec[32], resTag[16];
      SubEntry subs[32];
      JfAudioTrack auds[16];
      int nauds = 0;
      int nsubs = extract_ms_info(ms, srv, tok, vcodec, sizeof vcodec, acodec, sizeof acodec,
                                  resTag, sizeof resTag, subs, 32, auds, 16, &nauds);

      if (canDirect) {
        Stream *s = grow_stream_item(&r->items, &r->count, &r->cap);
        if (s) {
          snprintf(s->url, sizeof s->url,
                   "%s/Videos/%s/stream?static=true&MediaSourceId=%s&DeviceId=%s&api_key=%s",
                   srv, r->vid, msId, dev, tok ? tok : "");
          copy_str(s->addon, sizeof s->addon, "Jellyfin");
          copy_str(s->name, sizeof s->name, "Direct Play");
          snprintf(s->title, sizeof s->title, "%s%s%s%s%s%s%s",
                   msName[0] ? msName : "Direct",
                   resTag[0] ? " \xc2\xb7 " : "", resTag,
                   vcodec[0] ? " \xc2\xb7 " : "", vcodec,
                   acodec[0] ? " \xc2\xb7 " : "", acodec);
          if (cont[0]) snprintf(s->filename, sizeof s->filename, "%s.%s", msName[0] ? msName : "video", cont);
          s->size = sz;
          s->nsubs = nsubs;
          record_stream_meta(s->url, msId, sessId, "DirectPlay",
                             cont, vcodec, js_num(ms, "Bitrate", 0),
                             subs, nsubs, auds, nauds, -1);
        }
        if (!transUrl[0]) needHls = 1;
      }

      if (transUrl[0]) {
        append_jf_hls_stream(&r->items, &r->count, &r->cap,
                             ms, msId, msName, resTag, vcodec, acodec,
                             sessId, transUrl, subs, nsubs, auds, nauds);
        append_jf_transcode_options(&r->items, &r->count, &r->cap,
                                    ms, r->vid, msId, msName, sessId, transUrl,
                                    subs, nsubs, auds, nauds);
      }
    }
  }

  net_json_free(j);

  if (needHls && !r->forceTranscode && srv[0] && uid[0] && tok && tok[0]) {
    char url[600], hdr[512];
    snprintf(url, sizeof url, "%s/Items/%s/PlaybackInfo?UserId=%s", srv, r->vid, uid);
    jf_auth_header(hdr, sizeof hdr);

    cJSON *bodyObj = cJSON_CreateObject();
    cJSON_AddStringToObject(bodyObj, "UserId", uid);
    cJSON_AddBoolToObject(bodyObj, "EnableDirectPlay", 0);
    cJSON_AddBoolToObject(bodyObj, "EnableDirectStream", 1);
    cJSON_AddBoolToObject(bodyObj, "EnableTranscoding", 1);
    cJSON_AddBoolToObject(bodyObj, "AutoOpenLiveStream", 0);
    cJSON_AddItemToObject(bodyObj, "DeviceProfile", build_webos_device_profile(1));
    char *body = cJSON_PrintUnformatted(bodyObj);
    cJSON_Delete(bodyObj);

    net_post_hdr_t(url, body, "application/json", hdr, 15000, on_jf_hls_fallback, r);
    free(body);
    return;
  }

  finish_stream_req(r);
}

static cJSON *build_webos_device_profile(int forceTranscode) {
  double maxRate = atof(store_get("jfMaxBitrate", "120000000"));
  if (maxRate <= 0) maxRate = 120000000;

  cJSON *p = cJSON_CreateObject();
  cJSON_AddNumberToObject(p, "MaxStreamingBitrate", maxRate);
  cJSON_AddNumberToObject(p, "MaxStaticBitrate", maxRate);
  cJSON_AddNumberToObject(p, "MusicStreamingTranscodingBitrate", 384000);

  cJSON *dp = cJSON_CreateArray();
  if (!forceTranscode) {
    cJSON *d1 = cJSON_CreateObject();
    cJSON_AddStringToObject(d1, "Container", "mkv,mp4,m4v,mov,ts,webm");
    cJSON_AddStringToObject(d1, "Type", "Video");
    cJSON_AddStringToObject(d1, "VideoCodec", "h264,hevc,vp9,mpeg4,mpeg2video");
    cJSON_AddStringToObject(d1, "AudioCodec", "aac,ac3,eac3,mp3,flac,vorbis,opus,pcm_s16le,pcm_s24le");
    cJSON_AddItemToArray(dp, d1);
  }
  cJSON_AddItemToObject(p, "DirectPlayProfiles", dp);

  cJSON *tp = cJSON_CreateArray();
  cJSON *t1 = cJSON_CreateObject();
  cJSON_AddStringToObject(t1, "Container", "ts");
  cJSON_AddStringToObject(t1, "Type", "Video");
  cJSON_AddStringToObject(t1, "VideoCodec", "h264,hevc");
  cJSON_AddStringToObject(t1, "AudioCodec", "ac3,eac3,aac,mp3");
  cJSON_AddStringToObject(t1, "Protocol", "hls");
  cJSON_AddStringToObject(t1, "Context", "Streaming");
  cJSON_AddStringToObject(t1, "MaxAudioChannels", "6");
  cJSON_AddBoolToObject(t1, "BreakOnNonKeyFrames", 0);
  cJSON_AddItemToArray(tp, t1);
  cJSON_AddItemToObject(p, "TranscodingProfiles", tp);

  static const char *const SUB_TEXT_FMTS[] = { "srt", "vtt", "ass", "ssa", "subrip" };
  static const char *const SUB_IMG_FMTS[] = { "pgssub", "dvdsub" };
  cJSON *sp = cJSON_CreateArray();
  for (int i = 0; i < (int)(sizeof SUB_TEXT_FMTS / sizeof *SUB_TEXT_FMTS); i++) {
    cJSON *se = cJSON_CreateObject();
    cJSON_AddStringToObject(se, "Format", SUB_TEXT_FMTS[i]);
    cJSON_AddStringToObject(se, "Method", "External");
    cJSON_AddItemToArray(sp, se);
  }
  for (int i = 0; i < (int)(sizeof SUB_IMG_FMTS / sizeof *SUB_IMG_FMTS); i++) {
    cJSON *se = cJSON_CreateObject();
    cJSON_AddStringToObject(se, "Format", SUB_IMG_FMTS[i]);
    cJSON_AddStringToObject(se, "Method", "Embed");
    cJSON_AddItemToArray(sp, se);
  }
  cJSON_AddItemToObject(p, "SubtitleProfiles", sp);
  return p;
}

unsigned sb_streams_ex(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, StreamAnsCb ans, void *ud) {
  (void)type;
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !vid || !*vid || !sb_auth_key()) {
    if (done) done(0, ud);
    return 0;
  }

  JfStreamReq *r = calloc(1, sizeof *r);
  r->tok = ++streamTok;
  copy_str(r->vid, sizeof r->vid, vid);
  r->part = part;
  r->done = done;
  r->ans = ans;
  r->ud = ud;
  r->forceTranscode = !strcmp(store_get("jfPlayMode", "auto"), "transcode");

  if (ans) ans(1, 1, ud);

  char url[600], hdr[512];
  snprintf(url, sizeof url, "%s/Items/%s/PlaybackInfo?UserId=%s", srv, vid, uid);
  jf_auth_header(hdr, sizeof hdr);

  cJSON *bodyObj = cJSON_CreateObject();
  cJSON_AddStringToObject(bodyObj, "UserId", uid);
  cJSON_AddBoolToObject(bodyObj, "AutoOpenLiveStream", 1);
  cJSON_AddItemToObject(bodyObj, "DeviceProfile", build_webos_device_profile(r->forceTranscode));
  char *body = cJSON_PrintUnformatted(bodyObj);
  cJSON_Delete(bodyObj);

  net_post_hdr_t(url, body, "application/json", hdr, 15000, on_jf_playback_info, r);
  free(body);
  return r->tok;
}

unsigned sb_streams(const char *type, const char *vid, StreamPartCb part, StreamDoneCb done, void *ud) {
  return sb_streams_ex(type, vid, part, done, NULL, ud);
}

unsigned sb_streams_one(const char *type, const char *vid, int which, StreamPartCb part, StreamDoneCb done, void *ud) {
  (void)which;
  return sb_streams_ex(type, vid, part, done, NULL, ud);
}

unsigned sb_streams_probe(const char *type, const char *vid, int which, StreamPartCb part, StreamDoneCb done, void *ud) {
  (void)which;
  return sb_streams_ex(type, vid, part, done, NULL, ud);
}

/* ---- search suggestions (Jellyfin search) ------------------------------------------------- */
typedef struct {
  void (*cb)(ItemList *, char[6][128], int, void *);
  void *ud;
} SugReq;

static void on_jf_sug(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  SugReq *r = ud;
  cJSON *j = (st >= 200 && st < 300) ? net_json(b) : NULL;
  const cJSON *items = js_arr(j, "Items"), *x;
  ItemList *l = calloc(1, sizeof *l);
  l->items = calloc(16, sizeof(Item));
  char names[6][128];
  int nn = 0;
  memset(names, 0, sizeof names);

  if (items) {
    cJSON_ArrayForEach(x, items) {
      if (l->n >= 12) break;
      Item it;
      jf_item_to_sb(x, &it);
      if (!it.id[0]) continue;
      l->items[l->n++] = it;
      if (nn < 6) {
        int dup = 0;
        for (int i = 0; i < nn; i++) if (!strcasecmp(names[i], it.name)) dup = 1;
        if (!dup) copy_str(names[nn++], 128, it.name);
      }
    }
  } else {
    l->total = -1;
  }
  net_json_free(j);
  r->cb(l, names, nn, r->ud);
  free(r);
}

void sb_suggest(const char *q, void (*cb)(ItemList *list, char names[6][128], int nnames, void *ud), void *ud) {
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (!srv[0] || !uid[0] || !sb_auth_key()) {
    ItemList *l = calloc(1, sizeof *l);
    l->items = calloc(1, sizeof(Item));
    l->total = -1;
    char names[6][128];
    memset(names, 0, sizeof names);
    cb(l, names, 0, ud);
    return;
  }
  char enc[300], url[768], hdr[512];
  urlenc(q ? q : "", enc, sizeof enc);
  snprintf(url, sizeof url,
           "%s/Users/%s/Items?SearchTerm=%s&Recursive=true&IncludeItemTypes=Movie,Series,Video,MusicVideo&Limit=12&Fields=Overview,Genres,ProductionYear,CommunityRating,OfficialRating,RunTimeTicks,UserData",
           srv, uid, enc);
  jf_auth_header(hdr, sizeof hdr);
  SugReq *r = malloc(sizeof *r);
  r->cb = cb;
  r->ud = ud;
  net_get_hdr(url, hdr, on_jf_sug, r);
}

/* ---- Jellyfin OpenSubtitles (RemoteSearch/Subtitles) --------------------------------------- */
typedef struct {
  JfRemSubCb cb;
  void *ud;
} JfRemSearchCtx;

static void on_jf_rem_subs(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  JfRemSearchCtx *r = ud;
  int ok = (st >= 200 && st < 300);
  cJSON *j = ok ? net_json(b) : NULL;
  JfRemSub *out = calloc(40, sizeof *out);
  int cnt = 0;
  if (out && cJSON_IsArray(j)) {
    const cJSON *it;
    cJSON_ArrayForEach(it, j) {
      if (cnt >= 40) break;
      const char *id = js_str(it, "Id", "");
      if (!*id) continue;
      JfRemSub *s = &out[cnt++];
      copy_str(s->id, sizeof s->id, id);
      copy_str(s->name, sizeof s->name, js_str(it, "Name", id));
      copy_str(s->lang, sizeof s->lang, js_str(it, "ThreeLetterISOLanguageName", ""));
      copy_str(s->format, sizeof s->format, js_str(it, "Format", "srt"));
      copy_str(s->provider, sizeof s->provider, js_str(it, "ProviderName", "OpenSubtitles"));
      s->downloads = (int)js_num(it, "DownloadCount", 0);
      s->hashMatch = js_bool(it, "IsHashMatch", 0);
      s->forced = js_bool(it, "Forced", 0);
      s->hi = js_bool(it, "HearingImpaired", 0);
    }
  }
  net_json_free(j);
  if (r->cb) r->cb(out, cnt, ok, r->ud);
  else free(out);
  free(r);
}

void jf_remote_subs_search(const char *itemId, const char *lang3, JfRemSubCb cb, void *ud) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_auth_key() || !itemId || !*itemId || !lang3 || !*lang3) {
    if (cb) cb(NULL, 0, 0, ud);
    return;
  }
  char encId[160], encLang[32], url[640], hdr[512];
  urlenc(itemId, encId, sizeof encId);
  urlenc(lang3, encLang, sizeof encLang);
  snprintf(url, sizeof url, "%s/Items/%s/RemoteSearch/Subtitles/%s", srv, encId, encLang);
  jf_auth_header(hdr, sizeof hdr);
  JfRemSearchCtx *ctx = calloc(1, sizeof *ctx);
  if (!ctx) { if (cb) cb(NULL, 0, 0, ud); return; }
  ctx->cb = cb;
  ctx->ud = ud;
  net_get_hdr(url, hdr, on_jf_rem_subs, ctx);
}

typedef struct {
  char itemId[128], lang3[16], format[16];
  JfRemSubDlCb cb;
  void *ud;
} JfRemDlCtx;

static void on_jf_rem_item(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n;
  JfRemDlCtx *r = ud;
  if (st < 200 || st >= 300) {
    if (r->cb) r->cb(0, "", "", "", r->ud);
    free(r);
    return;
  }
  const char *srv = jf_server_url();
  const char *tok = sb_auth_key();
  cJSON *j = net_json(b);
  const cJSON *msArr = js_arr(j, "MediaSources");
  const cJSON *ms = msArr ? cJSON_GetArrayItem(msArr, 0) : NULL;
  const char *msId = ms ? js_str(ms, "Id", "") : "";
  const cJSON *streams = ms ? js_arr(ms, "MediaStreams") : NULL;
  const cJSON *bestMatch = NULL, *bestAny = NULL, *stObj;
  int bestMatchIdx = -1, bestAnyIdx = -1;
  cJSON_ArrayForEach(stObj, streams) {
    const char *stype = js_str(stObj, "Type", "");
    if (strcmp(stype, "Subtitle") || !js_bool(stObj, "IsExternal", 0)) continue;
    int idx = (int)js_num(stObj, "Index", -1);
    if (idx < 0) continue;
    const char *slang = js_str(stObj, "Language", "");
    if (idx >= bestAnyIdx) { bestAnyIdx = idx; bestAny = stObj; }
    if (r->lang3[0] && slang[0] && !strcasecmp(slang, r->lang3) && idx >= bestMatchIdx) {
      bestMatchIdx = idx;
      bestMatch = stObj;
    }
  }
  const cJSON *picked = bestMatch ? bestMatch : bestAny;
  int pickedIdx = bestMatch ? bestMatchIdx : bestAnyIdx;
  if (picked && pickedIdx >= 0 && msId[0]) {
    char ext[16] = "srt";
    const char *f = r->format;
    if (f[0] && (!strcasecmp(f, "ass") || !strcasecmp(f, "ssa") || !strcasecmp(f, "vtt") || !strcasecmp(f, "srt"))) {
      for (size_t k = 0; k < sizeof ext - 1 && f[k]; k++) {
        ext[k] = (f[k] >= 'A' && f[k] <= 'Z') ? (char)(f[k] + 32) : f[k];
        ext[k + 1] = 0;
      }
    }
    char subUrl[SB_SUB_URL];
    const char *du = js_str(picked, "DeliveryUrl", "");
    if (*du) {
      append_api_key(srv, du, tok, subUrl, sizeof subUrl);
    } else {
      snprintf(subUrl, sizeof subUrl, "%s/Videos/%s/%s/Subtitles/%d/0/Stream.%s?api_key=%s",
               srv, r->itemId, msId, pickedIdx, ext, tok ? tok : "");
    }
    char label[96];
    copy_str(label, sizeof label, js_str(picked, "DisplayTitle", js_str(picked, "Title", r->lang3)));
    if (r->cb) r->cb(1, subUrl, r->lang3[0] ? r->lang3 : js_str(picked, "Language", "und"), label, r->ud);
  } else {
    if (r->cb) r->cb(0, "", "", "", r->ud);
  }
  net_json_free(j);
  free(r);
}

static void on_jf_rem_dl_post(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n;
  JfRemDlCtx *r = ud;
  const char *srv = jf_server_url();
  const char *uid = sb_user_id();
  if (st < 200 || st >= 300 || !srv[0] || !uid[0] || !sb_auth_key()) {
    if (r->cb) r->cb(0, "", "", "", r->ud);
    free(r);
    return;
  }
  char encId[160], url[640], hdr[512];
  urlenc(r->itemId, encId, sizeof encId);
  snprintf(url, sizeof url, "%s/Users/%s/Items/%s?Fields=MediaSources", srv, uid, encId);
  jf_auth_header(hdr, sizeof hdr);
  net_get_hdr(url, hdr, on_jf_rem_item, r);
}

void jf_remote_sub_download(const char *itemId, const char *subId, const char *lang3, const char *format, JfRemSubDlCb cb, void *ud) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_auth_key() || !itemId || !*itemId || !subId || !*subId) {
    if (cb) cb(0, "", "", "", ud);
    return;
  }
  char encId[160], encSub[256], url[768], hdr[512];
  urlenc(itemId, encId, sizeof encId);
  urlenc(subId, encSub, sizeof encSub);
  snprintf(url, sizeof url, "%s/Items/%s/RemoteSearch/Subtitles/%s", srv, encId, encSub);
  jf_auth_header(hdr, sizeof hdr);
  JfRemDlCtx *ctx = calloc(1, sizeof *ctx);
  if (!ctx) { if (cb) cb(0, "", "", "", ud); return; }
  copy_str(ctx->itemId, sizeof ctx->itemId, itemId);
  if (lang3) copy_str(ctx->lang3, sizeof ctx->lang3, lang3);
  if (format) copy_str(ctx->format, sizeof ctx->format, format);
  ctx->cb = cb;
  ctx->ud = ud;
  net_post_hdr_t(url, "", "application/json", hdr, 20000, on_jf_rem_dl_post, ctx);
}
