/* Discord Rich Presence (RPC) client for Jellyfin Origin.
   Connects lazily to wss://gateway.discord.gg/?v=10&encoding=json only during playback or test. */
#include "core/discord.h"
#include "cJSON.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef DISCORD_UNIT_TEST
#include "core/httpd.h"
#include "core/net.h"
#include "core/sbrand.h"
#include "core/store.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define DC_SEND_FLAGS MSG_NOSIGNAL
#else
#define DC_SEND_FLAGS 0
#endif

#define DISCORD_UA "Mozilla/5.0 (Linux; Android 14; Pixel 8) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Mobile Safari/537.36"
#define DC_GW_DEFAULT "wss://gateway.discord.gg/?v=10&encoding=json"
#define DC_MAX_FRAME_PAYLOAD (8 * 1024 * 1024)
#define DC_ASSET_CACHE_CAP 32
#endif

/* ---- pure formatting & URL helpers ------------------------------------------------------ */

static void dc_copy_clamp_utf8(char *dst, size_t cap, const char *src, size_t maxBytes) {
  if (!cap) return;
  if (!src) { dst[0] = 0; return; }
  size_t lim = cap - 1;
  if (maxBytes < lim) lim = maxBytes;
  size_t n = strlen(src);
  if (n > lim) {
    n = lim;
    while (n > 0 && (((unsigned char)src[n]) & 0xc0) == 0x80) n--;
  }
  memcpy(dst, src, n);
  dst[n] = 0;
}

static int parse_ipv4_octets(const char *h, int o[4]) {
  int a = -1, b = -1, c = -1, d = -1;
  char extra = 0;
  if (sscanf(h, "%d.%d.%d.%d%c", &a, &b, &c, &d, &extra) != 4) return 0;
  if (a < 0 || a > 255 || b < 0 || b > 255 || c < 0 || c > 255 || d < 0 || d > 255) return 0;
  o[0] = a; o[1] = b; o[2] = c; o[3] = d;
  return 1;
}

static int ends_with_ci(const char *s, const char *suf) {
  size_t sl = strlen(s), xl = strlen(suf);
  return sl >= xl && !strcasecmp(s + sl - xl, suf);
}

int discord_is_public_image_url(const char *url) {
  if (!url || !*url) return 0;
  const char *p = NULL;
  if (!strncasecmp(url, "https://", 8)) p = url + 8;
  else if (!strncasecmp(url, "http://", 7)) p = url + 7;
  else return 0;

  /* extract host */
  const char *end = p;
  while (*end && *end != '/' && *end != '?' && *end != '#') end++;
  if (end <= p) return 0;

  char host[256];
  const char *hStart = p, *hEnd = end;
  if (*p == '[') {
    const char *rb = memchr(p, ']', (size_t)(end - p));
    if (!rb) return 0;
    hStart = p + 1;
    hEnd = rb;
  } else {
    const char *col = memchr(p, ':', (size_t)(end - p));
    if (col) hEnd = col;
  }
  size_t hl = (size_t)(hEnd - hStart);
  if (hl == 0 || hl >= sizeof host) return 0;
  for (size_t i = 0; i < hl; i++) host[i] = (char)tolower((unsigned char)hStart[i]);
  host[hl] = 0;

  /* trim trailing dot */
  while (hl > 0 && host[hl - 1] == '.') host[--hl] = 0;
  if (!hl) return 0;

  if (!strcmp(host, "localhost") || !strcmp(host, "::1") || !strcmp(host, "0.0.0.0")) return 0;
  if (ends_with_ci(host, ".local") || ends_with_ci(host, ".lan") ||
      ends_with_ci(host, ".home") || ends_with_ci(host, ".internal")) return 0;

  int o[4];
  if (parse_ipv4_octets(host, o)) {
    if (o[0] == 127 || o[0] == 10 || o[0] == 0) return 0;
    if (o[0] == 192 && o[1] == 168) return 0;
    if (o[0] == 169 && o[1] == 254) return 0;
    if (o[0] == 172 && o[1] >= 16 && o[1] <= 31) return 0;
    if (o[0] == 100 && o[1] >= 64 && o[1] <= 127) return 0; /* CGNAT / Tailscale */
  }
  return 1;
}

static void strip_api_key_param(const char *url, char *out, size_t cap) {
  if (!cap) return;
  const char *q = strchr(url, '?');
  if (!q) {
    dc_copy_clamp_utf8(out, cap, url, cap - 1);
    return;
  }
  const char *hash = strchr(q, '#');
  size_t baseLen = (size_t)(q - url);
  if (baseLen >= cap) {
    dc_copy_clamp_utf8(out, cap, url, cap - 1);
    return;
  }
  memcpy(out, url, baseLen);
  size_t pos = baseLen;
  int wroteQ = 0;
  const char *p = q + 1;
  const char *qEnd = hash ? hash : url + strlen(url);
  while (p < qEnd) {
    const char *amp = memchr(p, '&', (size_t)(qEnd - p));
    const char *segEnd = amp ? amp : qEnd;
    size_t sl = (size_t)(segEnd - p);
    int isApiKey = (sl >= 8 && !strncasecmp(p, "api_key=", 8)) ||
                   (sl == 7 && !strncasecmp(p, "api_key", 7));
    if (!isApiKey && sl > 0) {
      if (pos + 1 + sl + 1 >= cap) break;
      out[pos++] = wroteQ ? '&' : '?';
      wroteQ = 1;
      memcpy(out + pos, p, sl);
      pos += sl;
    }
    p = amp ? amp + 1 : qEnd;
  }
  if (hash && pos + strlen(hash) + 1 < cap) {
    size_t hl = strlen(hash);
    memcpy(out + pos, hash, hl);
    pos += hl;
  }
  out[pos] = 0;
}

void discord_pick_artwork_url(const DiscordPlayback *pb, char *out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!pb) return;
  if (pb->posterUrl[0] && discord_is_public_image_url(pb->posterUrl)) {
    strip_api_key_param(pb->posterUrl, out, cap);
    return;
  }
  if (pb->imdbId[0] == 't' && pb->imdbId[1] == 't' && isdigit((unsigned char)pb->imdbId[2])) {
    snprintf(out, cap, "https://images.metahub.space/poster/small/%s/img", pb->imdbId);
  }
}

char *discord_build_activity_json(const DiscordPlayback *pb, const DiscordFmtOpts *opt,
                                  long long nowMs, const char *largeAsset, const char *smallAsset) {
  if (!pb || !pb->active) return NULL;
  DiscordFmtOpts def;
  if (!opt) {
    memset(&def, 0, sizeof def);
    def.showPaused = 1;
    def.showTimestamps = 1;
    def.showArtwork = 1;
    opt = &def;
  }
  if (pb->isPaused && !opt->showPaused) return NULL;

  char details[132], state[132], largeText[132];
  details[0] = state[0] = largeText[0] = 0;

  if (pb->isEpisode) {
    const char *show = pb->seriesName[0] ? pb->seriesName : pb->title;
    dc_copy_clamp_utf8(details, sizeof details, show[0] ? show : "Jellyfin Origin", 128);
    char rawState[256];
    rawState[0] = 0;
    if (pb->season > 0 || pb->episode > 0) {
      if (pb->epTitle[0]) {
        snprintf(rawState, sizeof rawState, "S%02dE%02d \xc2\xb7 %s", pb->season, pb->episode, pb->epTitle);
      } else {
        snprintf(rawState, sizeof rawState, "S%02dE%02d", pb->season, pb->episode);
      }
    } else if (pb->epTitle[0]) {
      snprintf(rawState, sizeof rawState, "%s", pb->epTitle);
    }

    if (pb->isPaused) {
      char prefixed[280];
      if (rawState[0]) snprintf(prefixed, sizeof prefixed, "Paused \xc2\xb7 %s", rawState);
      else snprintf(prefixed, sizeof prefixed, "Paused");
      dc_copy_clamp_utf8(state, sizeof state, prefixed, 128);
    } else {
      dc_copy_clamp_utf8(state, sizeof state, rawState[0] ? rawState : "Watching on LG webOS", 128);
    }
    if (pb->year > 0) {
      char lt[280];
      snprintf(lt, sizeof lt, "%s (%d)", details, pb->year);
      dc_copy_clamp_utf8(largeText, sizeof largeText, lt, 128);
    } else {
      dc_copy_clamp_utf8(largeText, sizeof largeText, details, 128);
    }
  } else {
    char rawDet[280];
    const char *t = pb->title[0] ? pb->title : "Jellyfin Origin";
    if (pb->year > 0) snprintf(rawDet, sizeof rawDet, "%s (%d)", t, pb->year);
    else snprintf(rawDet, sizeof rawDet, "%s", t);
    dc_copy_clamp_utf8(details, sizeof details, rawDet, 128);
    dc_copy_clamp_utf8(state, sizeof state, pb->isPaused ? "Paused" : "Watching on LG webOS", 128);
    dc_copy_clamp_utf8(largeText, sizeof largeText, details, 128);
  }

  cJSON *obj = cJSON_CreateObject();
  if (!obj) return NULL;
  const char *appId = (opt->appId[0] != 0) ? opt->appId : DISCORD_DEFAULT_APP_ID;
  cJSON_AddStringToObject(obj, "name", "Jellyfin Origin");
  cJSON_AddNumberToObject(obj, "type", 3);
  cJSON_AddStringToObject(obj, "application_id", appId);
  if (opt->statusDisplayTitle) {
    cJSON_AddNumberToObject(obj, "status_display_type", 2);
  }
  cJSON_AddStringToObject(obj, "details", details);
  cJSON_AddStringToObject(obj, "state", state);

  if (opt->showTimestamps && !pb->isPaused && !pb->isLive && pb->durSec > 0.0) {
    double spd = (pb->speed > 0.1f && pb->speed <= 4.0f) ? (double)pb->speed : 1.0;
    double posMs = pb->posSec > 0.0 ? (pb->posSec * 1000.0) / spd : 0.0;
    double durMs = (pb->durSec * 1000.0) / spd;
    if (posMs > durMs) posMs = durMs;
    long long startMs = nowMs - (long long)llround(posMs);
    long long endMs = startMs + (long long)llround(durMs);
    cJSON *ts = cJSON_CreateObject();
    cJSON_AddNumberToObject(ts, "start", (double)startMs);
    cJSON_AddNumberToObject(ts, "end", (double)endMs);
    cJSON_AddItemToObject(obj, "timestamps", ts);
  }

  if (opt->showArtwork) {
    int hasLarge = largeAsset && largeAsset[0];
    int hasSmall = smallAsset && smallAsset[0];
    if (hasLarge || hasSmall) {
      cJSON *assets = cJSON_CreateObject();
      if (hasLarge) {
        cJSON_AddStringToObject(assets, "large_image", largeAsset);
        cJSON_AddStringToObject(assets, "large_text", largeText);
        if (hasSmall) {
          cJSON_AddStringToObject(assets, "small_image", smallAsset);
          cJSON_AddStringToObject(assets, "small_text", "Jellyfin Origin");
        }
      } else {
        cJSON_AddStringToObject(assets, "large_image", smallAsset);
        cJSON_AddStringToObject(assets, "large_text", "Jellyfin Origin");
      }
      cJSON_AddItemToObject(obj, "assets", assets);
    }
  }

  char *json = cJSON_PrintUnformatted(obj);
  cJSON_Delete(obj);
  return json;
}

/* ---- runtime Gateway client & main-thread integration ----------------------------------- */
#ifndef DISCORD_UNIT_TEST

enum {
  DC_OFF = 0,
  DC_IDLE,
  DC_CONNECTING,
  DC_CONNECTED,
  DC_AUTH_ERR,
  DC_ERROR
};

/* dynamic OpenSSL loader (same pattern as jf_ws.c) */
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;
typedef struct ssl_method_st SSL_METHOD;

static struct {
  int tried;
  int ok;
  const SSL_METHOD *(*tls_client_method)(void);
  const SSL_METHOD *(*sslv23_client_method)(void);
  SSL_CTX *(*ctx_new)(const SSL_METHOD *);
  void (*ctx_free)(SSL_CTX *);
  SSL *(*ssl_new)(SSL_CTX *);
  void (*ssl_free)(SSL *);
  int (*set_fd)(SSL *, int);
  long (*ctrl)(SSL *, int, long, void *);
  int (*connect)(SSL *);
  int (*read)(SSL *, void *, int);
  int (*write)(SSL *, const void *, int);
  int (*get_error)(const SSL *, int);
  int (*shutdown)(SSL *);
} ssl_api;

static int load_openssl(void) {
  if (ssl_api.tried) return ssl_api.ok;
  ssl_api.tried = 1;
  static const char *const LIBS[] = { "libssl.so.1.1", "libssl.so.1.0.0", "libssl.so.3", "libssl.so", NULL };
  void *h = NULL;
  for (int i = 0; LIBS[i] && !h; i++) h = dlopen(LIBS[i], RTLD_NOW);
  if (!h) {
    fprintf(stderr, "[discord] OpenSSL not available for wss://\n");
    return 0;
  }
  *(void **)(&ssl_api.tls_client_method) = dlsym(h, "TLS_client_method");
  *(void **)(&ssl_api.sslv23_client_method) = dlsym(h, "SSLv23_client_method");
  *(void **)(&ssl_api.ctx_new) = dlsym(h, "SSL_CTX_new");
  *(void **)(&ssl_api.ctx_free) = dlsym(h, "SSL_CTX_free");
  *(void **)(&ssl_api.ssl_new) = dlsym(h, "SSL_new");
  *(void **)(&ssl_api.ssl_free) = dlsym(h, "SSL_free");
  *(void **)(&ssl_api.set_fd) = dlsym(h, "SSL_set_fd");
  *(void **)(&ssl_api.ctrl) = dlsym(h, "SSL_ctrl");
  *(void **)(&ssl_api.connect) = dlsym(h, "SSL_connect");
  *(void **)(&ssl_api.read) = dlsym(h, "SSL_read");
  *(void **)(&ssl_api.write) = dlsym(h, "SSL_write");
  *(void **)(&ssl_api.get_error) = dlsym(h, "SSL_get_error");
  *(void **)(&ssl_api.shutdown) = dlsym(h, "SSL_shutdown");
  ssl_api.ok = (ssl_api.tls_client_method || ssl_api.sslv23_client_method) &&
               ssl_api.ctx_new && ssl_api.ctx_free && ssl_api.ssl_new && ssl_api.ssl_free &&
               ssl_api.set_fd && ssl_api.connect && ssl_api.read && ssl_api.write && ssl_api.get_error;
  return ssl_api.ok;
}

typedef struct {
  int fd;
  SSL_CTX *ctx;
  SSL *ssl;
} DcConn;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int workerStarted = 0;
static volatile int stopFlag = 0;

/* shared worker config & presence */
static char cfgToken[320];
static int cfgEnabled = 1;
static unsigned cfgGen = 0;
static char *desiredActivityJson = NULL; /* NULL = cleared */
static unsigned desiredVer = 0;
static volatile int dcState = DC_OFF;
static volatile int authErr = 0;
static volatile unsigned dcVersion = 1;
static volatile unsigned dcCredVersion = 1;

/* pending credentials from phone HTTP server */
static char pendingToken[320];
static char pendingAppId[32];
static char pendingUser[160];
static unsigned phoneGen = 0;
static unsigned seenPhoneGen = 0;

/* main-thread state */
static char cachedUser[160];
static int cachedSignedIn = 0;
static DiscordPlayback curPb;
static double lastPbSentMono = 0.0;
static double testUntilMono = 0.0;
static int inited = 0;

/* external-asset cache (main thread only) */
typedef struct {
  char appId[32];
  char url[512];
  char asset[256];
  int failed;
  int inflight;
  double at;
} AssetEntry;
static AssetEntry assetCache[DC_ASSET_CACHE_CAP];
static int assetNextSlot = 0;

static double mono_sec(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

static long long now_epoch_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (long long)tv.tv_sec * 1000LL + (long long)(tv.tv_usec / 1000);
}

static void bump_version(void) {
  __atomic_add_fetch(&dcVersion, 1, __ATOMIC_RELAXED);
}

static void b64_enc(const unsigned char *in, size_t len, char *out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < len; i += 3) {
    unsigned v = ((unsigned)in[i] << 16) |
                 (i + 1 < len ? (unsigned)in[i + 1] << 8 : 0) |
                 (i + 2 < len ? in[i + 2] : 0);
    out[o++] = T[(v >> 18) & 63];
    out[o++] = T[(v >> 12) & 63];
    out[o++] = i + 1 < len ? T[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < len ? T[v & 63] : '=';
  }
  out[o] = 0;
}

static void trim_token_quotes(const char *raw, char *out, size_t cap) {
  if (!cap) return;
  out[0] = 0;
  if (!raw) return;
  while (*raw && isspace((unsigned char)*raw)) raw++;
  size_t n = strlen(raw);
  while (n > 0 && isspace((unsigned char)raw[n - 1])) n--;
  if (n >= 2 && ((raw[0] == '"' && raw[n - 1] == '"') || (raw[0] == '\'' && raw[n - 1] == '\''))) {
    raw++;
    n -= 2;
  }
  while (n > 0 && isspace((unsigned char)*raw)) { raw++; n--; }
  while (n > 0 && isspace((unsigned char)raw[n - 1])) n--;
  if (n >= cap) n = cap - 1;
  memcpy(out, raw, n);
  out[n] = 0;
}

static int token_shape_ok(const char *tok) {
  size_t n = strlen(tok);
  if (n < 20 || n > 256) return 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)tok[i];
    if (c <= 0x20 || c >= 0x7f) return 0;
  }
  return 1;
}

static int appid_shape_ok(const char *id) {
  size_t n = strlen(id);
  if (n < 16 || n > 24) return 0;
  for (size_t i = 0; i < n; i++) {
    if (!isdigit((unsigned char)id[i])) return 0;
  }
  return 1;
}

/* ---- phone QR validation callback (runs on httpd thread) -------------------------------- */
static int discord_from_phone(const char *rawToken, const char *rawAppId) {
  char tok[320], appId[32];
  trim_token_quotes(rawToken, tok, sizeof tok);
  if (!token_shape_ok(tok)) {
    fprintf(stderr, "[discord] rejected malformed token (len=%zu)\n", strlen(tok));
    return 0;
  }

  trim_token_quotes(rawAppId, appId, sizeof appId);
  if (!appId[0]) {
    snprintf(appId, sizeof appId, "%s", DISCORD_DEFAULT_APP_ID);
  } else if (!appid_shape_ok(appId)) {
    fprintf(stderr, "[discord] rejected malformed appId\n");
    return 0;
  }

  char hdr[384];
  snprintf(hdr, sizeof hdr, "Authorization: %s", tok);
  size_t len = 0;
  int st = 0;
  unsigned char *body = net_fetch_sync_hdr("https://discord.com/api/v10/users/@me", hdr, &len, &st, 8000);
  if (st != 200 || !body) {
    fprintf(stderr, "[discord] /users/@me rejected token (status=%d)\n", st);
    free(body);
    return 0;
  }
  cJSON *j = cJSON_Parse((const char *)body);
  free(body);
  if (!j) return 0;

  const cJSON *jid = cJSON_GetObjectItemCaseSensitive(j, "id");
  const cJSON *juser = cJSON_GetObjectItemCaseSensitive(j, "username");
  const cJSON *jglob = cJSON_GetObjectItemCaseSensitive(j, "global_name");
  if (!cJSON_IsString(jid) || !jid->valuestring[0]) {
    cJSON_Delete(j);
    return 0;
  }
  const char *uname = (cJSON_IsString(juser) && juser->valuestring[0]) ? juser->valuestring : jid->valuestring;
  const char *gname = (cJSON_IsString(jglob) && jglob->valuestring[0]) ? jglob->valuestring : "";

  char disp[160];
  if (gname[0] && strcasecmp(gname, uname) != 0) {
    snprintf(disp, sizeof disp, "%s (@%s)", gname, uname);
  } else {
    snprintf(disp, sizeof disp, "@%s", uname);
  }
  cJSON_Delete(j);

  pthread_mutex_lock(&mu);
  snprintf(pendingToken, sizeof pendingToken, "%s", tok);
  snprintf(pendingAppId, sizeof pendingAppId, "%s", appId);
  snprintf(pendingUser, sizeof pendingUser, "%s", disp);
  phoneGen++;
  pthread_mutex_unlock(&mu);
  fprintf(stderr, "[discord] validated token for %s\n", disp);
  return 1;
}

/* ---- external-asset proxy cache (main thread only via net_post_hdr_t) ------------------- */
typedef struct {
  int slot;
  char appId[32];
  char url[512];
} AssetReqCtx;

static void push_presence_to_worker(int force);

static void on_asset_done(int status, const unsigned char *body, size_t len, void *ud) {
  AssetReqCtx *ctx = ud;
  int slot = ctx->slot;
  if (slot < 0 || slot >= DC_ASSET_CACHE_CAP) { free(ctx); return; }
  AssetEntry *e = &assetCache[slot];
  /* ensure entry still matches request */
  if (strcmp(e->appId, ctx->appId) != 0 || strcmp(e->url, ctx->url) != 0) {
    free(ctx);
    return;
  }
  e->inflight = 0;
  e->at = mono_sec();
  int got = 0;
  if (status >= 200 && status < 300 && body && len > 0) {
    cJSON *arr = net_json(body);
    if (cJSON_IsArray(arr)) {
      const cJSON *item = cJSON_GetArrayItem(arr, 0);
      const cJSON *path = item ? cJSON_GetObjectItemCaseSensitive(item, "external_asset_path") : NULL;
      if (cJSON_IsString(path) && path->valuestring[0]) {
        const char *p = path->valuestring;
        if (!strncmp(p, "mp:", 3)) snprintf(e->asset, sizeof e->asset, "%s", p);
        else snprintf(e->asset, sizeof e->asset, "mp:%s", p);
        e->failed = 0;
        got = 1;
      }
    }
    if (arr) net_json_free(arr);
  }
  if (!got) {
    e->failed = 1;
    e->asset[0] = 0;
    fprintf(stderr, "[discord] external-assets failed (status=%d) for %.80s\n", status, ctx->url);
  } else {
    push_presence_to_worker(1);
  }
  free(ctx);
}

static const char *resolve_asset(const char *appId, const char *tok, const char *url) {
  if (!url || !*url || !appId || !*appId || !tok || !*tok) return "";
  double now = mono_sec();
  for (int i = 0; i < DC_ASSET_CACHE_CAP; i++) {
    AssetEntry *e = &assetCache[i];
    if (!e->url[0]) continue;
    if (!strcmp(e->appId, appId) && !strcmp(e->url, url)) {
      if (e->inflight) return "";
      if (!e->failed && e->asset[0]) return e->asset;
      if (e->failed && now - e->at < 300.0) return "";
      /* retry expired failure */
      e->inflight = 1;
      e->at = now;
      cJSON *root = cJSON_CreateObject();
      cJSON *urls = cJSON_AddArrayToObject(root, "urls");
      cJSON_AddItemToArray(urls, cJSON_CreateString(url));
      char *payload = cJSON_PrintUnformatted(root);
      cJSON_Delete(root);
      if (!payload) { e->inflight = 0; return ""; }
      char ep[128], hdr[640];
      snprintf(ep, sizeof ep, "https://discord.com/api/v10/applications/%s/external-assets", appId);
      snprintf(hdr, sizeof hdr, "Authorization: %s\nUser-Agent: %s", tok, DISCORD_UA);
      AssetReqCtx *ctx = calloc(1, sizeof *ctx);
      ctx->slot = i;
      snprintf(ctx->appId, sizeof ctx->appId, "%s", appId);
      snprintf(ctx->url, sizeof ctx->url, "%s", url);
      net_post_hdr_t(ep, payload, "application/json", hdr, 10000, on_asset_done, ctx);
      free(payload);
      return "";
    }
  }

  /* insert new entry */
  int slot = assetNextSlot;
  assetNextSlot = (assetNextSlot + 1) % DC_ASSET_CACHE_CAP;
  AssetEntry *e = &assetCache[slot];
  memset(e, 0, sizeof *e);
  snprintf(e->appId, sizeof e->appId, "%s", appId);
  snprintf(e->url, sizeof e->url, "%s", url);
  e->inflight = 1;
  e->at = now;

  cJSON *root = cJSON_CreateObject();
  cJSON *urls = cJSON_AddArrayToObject(root, "urls");
  cJSON_AddItemToArray(urls, cJSON_CreateString(url));
  char *payload = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!payload) { e->inflight = 0; return ""; }
  char ep[128], hdr[640];
  snprintf(ep, sizeof ep, "https://discord.com/api/v10/applications/%s/external-assets", appId);
  snprintf(hdr, sizeof hdr, "Authorization: %s\nUser-Agent: %s", tok, DISCORD_UA);
  AssetReqCtx *ctx = calloc(1, sizeof *ctx);
  ctx->slot = slot;
  snprintf(ctx->appId, sizeof ctx->appId, "%s", appId);
  snprintf(ctx->url, sizeof ctx->url, "%s", url);
  net_post_hdr_t(ep, payload, "application/json", hdr, 10000, on_asset_done, ctx);
  free(payload);
  return "";
}

static void clear_asset_cache(void) {
  memset(assetCache, 0, sizeof assetCache);
  assetNextSlot = 0;
}

/* ---- socket + TLS WebSocket transport --------------------------------------------------- */
static void dc_conn_close(DcConn *c) {
  if (c->ssl) {
    if (ssl_api.shutdown) ssl_api.shutdown(c->ssl);
    ssl_api.ssl_free(c->ssl);
    c->ssl = NULL;
  }
  if (c->ctx) {
    ssl_api.ctx_free(c->ctx);
    c->ctx = NULL;
  }
  if (c->fd >= 0) {
    close(c->fd);
    c->fd = -1;
  }
}

static int dc_wait_fd(int fd, short events, int timeoutMs, unsigned gen) {
  int left = timeoutMs;
  while (left > 0) {
    if (stopFlag || cfgGen != gen) return -2;
    int slice = left > 200 ? 200 : left;
    struct pollfd pfd = { fd, events, 0 };
    int r = poll(&pfd, 1, slice);
    if (r > 0) return (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) && !(pfd.revents & events) ? -1 : 1;
    if (r < 0 && errno != EINTR) return -1;
    left -= slice;
  }
  return 0;
}

static int dc_parse_wss_url(const char *url, char *host, size_t hcap, char *port, size_t pcap, char *path, size_t pathCap) {
  const char *p = url && *url ? url : DC_GW_DEFAULT;
  if (!strncasecmp(p, "wss://", 6)) p += 6;
  else if (!strncasecmp(p, "https://", 8)) p += 8;
  else return 0;

  const char *slash = strchr(p, '/');
  const char *hpEnd = slash ? slash : p + strlen(p);
  if (hpEnd <= p) return 0;

  if (slash) snprintf(path, pathCap, "%s", slash);
  else snprintf(path, pathCap, "/?v=10&encoding=json");
  if (!strchr(path, '?')) {
    size_t pl = strlen(path);
    snprintf(path + pl, pathCap - pl, "?v=10&encoding=json");
  }

  const char *hStart = p, *hEnd = hpEnd, *pStart = NULL;
  if (*p == '[') {
    const char *rb = memchr(p, ']', (size_t)(hpEnd - p));
    if (!rb) return 0;
    hStart = p + 1;
    hEnd = rb;
    if (rb + 1 < hpEnd && rb[1] == ':') pStart = rb + 2;
  } else {
    const char *col = memchr(p, ':', (size_t)(hpEnd - p));
    if (col) { hEnd = col; pStart = col + 1; }
  }
  if (hEnd <= hStart || (size_t)(hEnd - hStart) >= hcap) return 0;
  memcpy(host, hStart, (size_t)(hEnd - hStart));
  host[hEnd - hStart] = 0;

  if (pStart && pStart < hpEnd) {
    size_t plen = (size_t)(hpEnd - pStart);
    if (!plen || plen >= pcap) return 0;
    memcpy(port, pStart, plen);
    port[plen] = 0;
  } else {
    snprintf(port, pcap, "443");
  }
  return 1;
}

static int dc_raw_write_all(DcConn *c, const void *buf, size_t len, unsigned gen, int allowStop) {
  const unsigned char *p = buf;
  size_t sent = 0;
  while (sent < len) {
    if (!allowStop && (stopFlag || cfgGen != gen)) return -1;
    int n = ssl_api.write(c->ssl, p + sent, (int)(len - sent));
    if (n > 0) { sent += (size_t)n; continue; }
    int err = ssl_api.get_error(c->ssl, n);
    if (err == 2 || err == 3) {
      if (allowStop) {
        struct pollfd pfd = { c->fd, err == 2 ? POLLIN : POLLOUT, 0 };
        if (poll(&pfd, 1, 500) <= 0) return -1;
        continue;
      }
      if (dc_wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, 5000, gen) <= 0) return -1;
      continue;
    }
    return -1;
  }
  return 0;
}

static int dc_raw_read_some(DcConn *c, void *buf, size_t cap, int timeoutMs, unsigned gen) {
  for (;;) {
    if (stopFlag || cfgGen != gen) return -2;
    int n = ssl_api.read(c->ssl, buf, (int)cap);
    if (n > 0) return n;
    if (n == 0) return 0;
    int err = ssl_api.get_error(c->ssl, n);
    if (err == 2 || err == 3) {
      int wr = dc_wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, timeoutMs, gen);
      if (wr == 0) return -3; /* timeout */
      if (wr < 0) return wr;
      continue;
    }
    return -1;
  }
}

static int dc_read_exact(DcConn *c, unsigned char *buf, size_t need, int timeoutMs, unsigned gen) {
  size_t got = 0;
  while (got < need) {
    int n = dc_raw_read_some(c, buf + got, need - got, timeoutMs, gen);
    if (n <= 0) return (n == -3 && got == 0) ? -3 : -1;
    got += (size_t)n;
  }
  return 1;
}

static int dc_send_frame_ex(DcConn *c, unsigned char opcode, const unsigned char *data, size_t len, unsigned gen, int allowStop) {
  unsigned char hdr[14];
  size_t hl = 0;
  hdr[hl++] = (unsigned char)(0x80 | (opcode & 0x0f));
  if (len < 126) {
    hdr[hl++] = (unsigned char)(0x80 | len);
  } else if (len < 65536) {
    hdr[hl++] = 0x80 | 126;
    hdr[hl++] = (unsigned char)((len >> 8) & 0xff);
    hdr[hl++] = (unsigned char)(len & 0xff);
  } else {
    hdr[hl++] = 0x80 | 127;
    for (int i = 7; i >= 0; i--) hdr[hl++] = (unsigned char)(((uint64_t)len >> (i * 8)) & 0xff);
  }
  unsigned char mask[4] = { 0x5d, 0x2b, 0x8a, 0x19 };
  sb_random(mask, sizeof mask);
  memcpy(hdr + hl, mask, 4);
  hl += 4;

  unsigned char *frame = malloc(hl + len);
  if (!frame) return -1;
  memcpy(frame, hdr, hl);
  for (size_t i = 0; i < len; i++) frame[hl + i] = data[i] ^ mask[i & 3];
  int rc = dc_raw_write_all(c, frame, hl + len, gen, allowStop);
  free(frame);
  return rc;
}

static int dc_send_frame(DcConn *c, unsigned char opcode, const unsigned char *data, size_t len, unsigned gen) {
  return dc_send_frame_ex(c, opcode, data, len, gen, 0);
}

static int dc_send_text(DcConn *c, const char *s, unsigned gen) {
  return dc_send_frame(c, 1, (const unsigned char *)s, strlen(s), gen);
}

static int dc_ws_connect(DcConn *c, const char *gwUrl, unsigned gen) {
  memset(c, 0, sizeof *c);
  c->fd = -1;
  if (!load_openssl()) return -1;

  char host[256], port[16], path[256];
  if (!dc_parse_wss_url(gwUrl, host, sizeof host, port, sizeof port, path, sizeof path)) return -1;

  struct addrinfo hints, *res = NULL;
  memset(&hints, 0, sizeof hints);
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  if (getaddrinfo(host, port, &hints, &res) != 0 || !res) return -1;

  for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
    if (stopFlag || cfgGen != gen) break;
    int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
    if (fd < 0) continue;
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int rc = connect(fd, ai->ai_addr, ai->ai_addrlen);
    if (rc < 0 && errno != EINPROGRESS) { close(fd); continue; }
    if (rc < 0) {
      if (dc_wait_fd(fd, POLLOUT, 8000, gen) <= 0) { close(fd); continue; }
      int soerr = 0;
      socklen_t sl = sizeof soerr;
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0 || soerr != 0) { close(fd); continue; }
    }
    c->fd = fd;
    break;
  }
  freeaddrinfo(res);
  if (c->fd < 0) return -1;

  const SSL_METHOD *meth = ssl_api.tls_client_method ? ssl_api.tls_client_method() : ssl_api.sslv23_client_method();
  c->ctx = meth ? ssl_api.ctx_new(meth) : NULL;
  c->ssl = c->ctx ? ssl_api.ssl_new(c->ctx) : NULL;
  if (!c->ssl || !ssl_api.set_fd(c->ssl, c->fd)) { dc_conn_close(c); return -1; }
  if (ssl_api.ctrl) ssl_api.ctrl(c->ssl, 55 /* SSL_CTRL_SET_TLSEXT_HOSTNAME */, 0, host);
  for (;;) {
    int rc = ssl_api.connect(c->ssl);
    if (rc == 1) break;
    int err = ssl_api.get_error(c->ssl, rc);
    if (err == 2 || err == 3) {
      if (dc_wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, 8000, gen) <= 0) { dc_conn_close(c); return -1; }
      continue;
    }
    dc_conn_close(c);
    return -1;
  }

  unsigned char rnd[16];
  sb_random(rnd, sizeof rnd);
  char wsKey[32];
  b64_enc(rnd, sizeof rnd, wsKey);

  char req[1024];
  int showPort = strcmp(port, "443") != 0;
  int rn = snprintf(req, sizeof req,
                    "GET %s HTTP/1.1\r\n"
                    "Host: %s%s%s\r\n"
                    "User-Agent: %s\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Key: %s\r\n"
                    "Sec-WebSocket-Version: 13\r\n\r\n",
                    path, host, showPort ? ":" : "", showPort ? port : "",
                    DISCORD_UA, wsKey);
  if (rn <= 0 || rn >= (int)sizeof req || dc_raw_write_all(c, req, (size_t)rn, gen, 0) < 0) {
    dc_conn_close(c);
    return -1;
  }

  char hdrBuf[2048];
  size_t hn = 0;
  double deadline = mono_sec() + 8.0;
  while (hn + 1 < sizeof hdrBuf) {
    int leftMs = (int)((deadline - mono_sec()) * 1000.0);
    if (leftMs <= 0) { dc_conn_close(c); return -1; }
    int n = dc_raw_read_some(c, hdrBuf + hn, 1, leftMs, gen);
    if (n <= 0) { dc_conn_close(c); return -1; }
    hn += (size_t)n;
    hdrBuf[hn] = 0;
    if (hn >= 4 && !memcmp(hdrBuf + hn - 4, "\r\n\r\n", 4)) break;
  }
  if (!strstr(hdrBuf, " 101 ")) {
    fprintf(stderr, "[discord] gw upgrade failed: %.80s\n", hdrBuf);
    dc_conn_close(c);
    return -1;
  }
  return 0;
}

static int send_presence_op3_ex(DcConn *c, const char *activityJson, unsigned gen, int allowStop) {
  size_t actLen = activityJson ? strlen(activityJson) : 0;
  size_t cap = actLen + 128;
  char *buf = malloc(cap);
  if (!buf) return -1;
  snprintf(buf, cap, "{\"op\":3,\"d\":{\"since\":0,\"activities\":[%s],\"status\":\"online\",\"afk\":false}}",
           activityJson ? activityJson : "");
  int rc = dc_send_frame_ex(c, 1, (const unsigned char *)buf, strlen(buf), gen, allowStop);
  free(buf);
  return rc;
}

static int send_presence_op3(DcConn *c, const char *activityJson, unsigned gen) {
  return send_presence_op3_ex(c, activityJson, gen, 0);
}

static int send_heartbeat(DcConn *c, int64_t seq, unsigned gen) {
  char buf[64];
  if (seq >= 0) snprintf(buf, sizeof buf, "{\"op\":1,\"d\":%lld}", (long long)seq);
  else snprintf(buf, sizeof buf, "{\"op\":1,\"d\":null}");
  return dc_send_text(c, buf, gen);
}

static int send_identify(DcConn *c, const char *tok, unsigned gen) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "op", 2);
  cJSON *d = cJSON_AddObjectToObject(root, "d");
  cJSON_AddStringToObject(d, "token", tok);
  cJSON *props = cJSON_AddObjectToObject(d, "properties");
  cJSON_AddStringToObject(props, "os", "Linux");
  cJSON_AddStringToObject(props, "browser", "Chrome");
  cJSON_AddStringToObject(props, "device", "LG webOS TV");
  cJSON *pres = cJSON_AddObjectToObject(d, "presence");
  cJSON_AddStringToObject(pres, "status", "online");
  cJSON_AddNumberToObject(pres, "since", 0);
  cJSON_AddArrayToObject(pres, "activities");
  cJSON_AddBoolToObject(pres, "afk", 0);
  char *s = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!s) return -1;
  int rc = dc_send_text(c, s, gen);
  free(s);
  return rc;
}

static int send_resume(DcConn *c, const char *tok, const char *sessionId, int64_t seq, unsigned gen) {
  cJSON *root = cJSON_CreateObject();
  cJSON_AddNumberToObject(root, "op", 6);
  cJSON *d = cJSON_AddObjectToObject(root, "d");
  cJSON_AddStringToObject(d, "token", tok);
  cJSON_AddStringToObject(d, "session_id", sessionId);
  cJSON_AddNumberToObject(d, "seq", (double)seq);
  char *s = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (!s) return -1;
  int rc = dc_send_text(c, s, gen);
  free(s);
  return rc;
}

static void set_dc_state(int st) {
  int prev = __atomic_load_n(&dcState, __ATOMIC_RELAXED);
  if (prev != st) {
    __atomic_store_n(&dcState, st, __ATOMIC_RELAXED);
    bump_version();
  }
}

/* ---- worker thread ---------------------------------------------------------------------- */
static void *discord_worker(void *arg) {
  (void)arg;
  char sessionId[128] = "";
  char resumeUrl[256] = "";
  int64_t lastSeq = -1;
  int backoffSec = 3;

  while (!stopFlag) {
    char tok[320];
    int enabled = 0, aerr = 0, wantActive = 0;
    unsigned gen = 0;
    pthread_mutex_lock(&mu);
    snprintf(tok, sizeof tok, "%s", cfgToken);
    enabled = cfgEnabled;
    gen = cfgGen;
    aerr = authErr;
    wantActive = (desiredActivityJson != NULL);
    pthread_mutex_unlock(&mu);

    if (!enabled || !tok[0]) {
      sessionId[0] = 0;
      resumeUrl[0] = 0;
      lastSeq = -1;
      set_dc_state(DC_OFF);
      usleep(250000);
      continue;
    }
    if (aerr) {
      set_dc_state(DC_AUTH_ERR);
      usleep(300000);
      continue;
    }
    if (!wantActive) {
      set_dc_state(DC_IDLE);
      usleep(250000);
      continue;
    }

    set_dc_state(DC_CONNECTING);
    DcConn conn;
    int canResume = sessionId[0] && lastSeq >= 0 && resumeUrl[0];
    const char *gwUrl = canResume ? resumeUrl : DC_GW_DEFAULT;
    if (dc_ws_connect(&conn, gwUrl, gen) != 0) {
      if (stopFlag) break;
      pthread_mutex_lock(&mu);
      int stillSame = (cfgGen == gen && cfgEnabled && cfgToken[0] && !authErr);
      pthread_mutex_unlock(&mu);
      if (stillSame) {
        set_dc_state(DC_ERROR);
        for (int i = 0; i < backoffSec * 5 && !stopFlag && cfgGen == gen; i++) usleep(200000);
        backoffSec = backoffSec * 2;
        if (backoffSec > 30) backoffSec = 30;
      }
      continue;
    }

    fprintf(stderr, "[discord] gateway connected (%s)\n", canResume ? "resume" : "identify");
    double hbIntervalSec = 41.25;
    double nextHbAt = mono_sec() + 15.0;
    int hbAcked = 1;
    int gotHello = 0;
    int ready = 0;
    int shouldReconnect = 0;
    int fatalAuth = 0;
    unsigned lastSentVer = 0;
    double lastPresSendAt = 0.0;
    double idleSince = 0.0;
    unsigned char *msgBuf = NULL;
    size_t msgLen = 0, msgCap = 0;
    unsigned char msgOpcode = 0;

    while (!stopFlag && cfgGen == gen) {
      double now = mono_sec();

      /* check config / clear / presence push */
      char *sendJson = NULL;
      int doSend = 0, isClear = 0, hasDesired = 0, disNow = 0;
      unsigned curVer = 0;
      pthread_mutex_lock(&mu);
      disNow = (!cfgEnabled || !cfgToken[0] || authErr);
      curVer = desiredVer;
      hasDesired = (desiredActivityJson != NULL);
      if (ready && !disNow && curVer != lastSentVer) {
        double minWait = hasDesired ? 4.0 : 0.8;
        if (lastPresSendAt <= 0.0 || now - lastPresSendAt >= minWait) {
          if (desiredActivityJson) sendJson = strdup(desiredActivityJson);
          else isClear = 1;
          doSend = 1;
          lastSentVer = curVer;
        }
      }
      pthread_mutex_unlock(&mu);

      if (disNow) {
        if (ready) (void)send_presence_op3(&conn, NULL, gen);
        break;
      }

      if (doSend) {
        if (send_presence_op3(&conn, sendJson, gen) != 0) {
          free(sendJson);
          shouldReconnect = 1;
          break;
        }
        lastPresSendAt = now;
        if (isClear) idleSince = now;
        else idleSince = 0.0;
        free(sendJson);
      }

      /* idle disconnect when cleared for >= 15s */
      if (ready && !hasDesired && idleSince > 0.0 && now - idleSince >= 15.0) {
        fprintf(stderr, "[discord] idle disconnect after clearing presence\n");
        sessionId[0] = 0;
        resumeUrl[0] = 0;
        lastSeq = -1;
        set_dc_state(DC_IDLE);
        break;
      }

      /* heartbeat */
      if (gotHello && now >= nextHbAt) {
        if (!hbAcked) {
          fprintf(stderr, "[discord] heartbeat ACK missed, reconnecting\n");
          shouldReconnect = 1;
          break;
        }
        hbAcked = 0;
        if (send_heartbeat(&conn, lastSeq, gen) != 0) {
          shouldReconnect = 1;
          break;
        }
        nextHbAt = now + hbIntervalSec;
      }

      unsigned char h[2];
      int r = dc_read_exact(&conn, h, 2, 250, gen);
      if (r == -3) continue;
      if (r <= 0) { shouldReconnect = 1; break; }

      int fin = (h[0] & 0x80) != 0;
      unsigned char op = h[0] & 0x0f;
      int masked = (h[1] & 0x80) != 0;
      uint64_t plen = h[1] & 0x7f;
      if (plen == 126) {
        unsigned char ext[2];
        if (dc_read_exact(&conn, ext, 2, 5000, gen) <= 0) { shouldReconnect = 1; break; }
        plen = ((uint64_t)ext[0] << 8) | ext[1];
      } else if (plen == 127) {
        unsigned char ext[8];
        if (dc_read_exact(&conn, ext, 8, 5000, gen) <= 0) { shouldReconnect = 1; break; }
        plen = 0;
        for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
      }
      if (plen > DC_MAX_FRAME_PAYLOAD) {
        fprintf(stderr, "[discord] frame too large (%llu)\n", (unsigned long long)plen);
        shouldReconnect = 1;
        break;
      }

      unsigned char mask[4] = { 0 };
      if (masked && dc_read_exact(&conn, mask, 4, 5000, gen) <= 0) { shouldReconnect = 1; break; }
      unsigned char *payload = malloc((size_t)plen + 1);
      if (!payload) { shouldReconnect = 1; break; }
      if (plen > 0 && dc_read_exact(&conn, payload, (size_t)plen, 10000, gen) <= 0) {
        free(payload);
        shouldReconnect = 1;
        break;
      }
      if (masked) {
        for (size_t i = 0; i < (size_t)plen; i++) payload[i] ^= mask[i & 3];
      }
      payload[plen] = 0;

      if (op == 8) { /* Close */
        int code = 0;
        if (plen >= 2) code = ((int)payload[0] << 8) | payload[1];
        fprintf(stderr, "[discord] gateway closed (code=%d)\n", code);
        free(payload);
        if (code == 4004) {
          fatalAuth = 1;
          __atomic_store_n(&authErr, 1, __ATOMIC_RELAXED);
          set_dc_state(DC_AUTH_ERR);
        } else {
          if (code == 4007 || code == 4009) { sessionId[0] = 0; resumeUrl[0] = 0; lastSeq = -1; }
          shouldReconnect = 1;
        }
        break;
      } else if (op == 9) { /* Ping */
        (void)dc_send_frame(&conn, 10, payload, (size_t)plen, gen);
        free(payload);
        continue;
      } else if (op == 10) { /* Pong */
        free(payload);
        continue;
      }

      /* handle text/continuation frames */
      if (op == 1 || op == 0) {
        if (op == 1) { msgLen = 0; msgOpcode = 1; }
        if (msgOpcode == 1) {
          if (msgLen + (size_t)plen + 1 > msgCap) {
            size_t nc = (msgLen + (size_t)plen + 1) * 2;
            if (nc > DC_MAX_FRAME_PAYLOAD + 1) nc = DC_MAX_FRAME_PAYLOAD + 1;
            unsigned char *nb = realloc(msgBuf, nc);
            if (!nb) { free(payload); shouldReconnect = 1; break; }
            msgBuf = nb;
            msgCap = nc;
          }
          if (plen > 0) memcpy(msgBuf + msgLen, payload, (size_t)plen);
          msgLen += (size_t)plen;
          msgBuf[msgLen] = 0;
        }
        free(payload);
        if (!fin) continue;
        if (msgOpcode != 1 || !msgBuf) continue;
        msgOpcode = 0;

        cJSON *msg = cJSON_Parse((const char *)msgBuf);
        if (!msg) continue;

        const cJSON *jOp = cJSON_GetObjectItemCaseSensitive(msg, "op");
        const cJSON *jS = cJSON_GetObjectItemCaseSensitive(msg, "s");
        const cJSON *jT = cJSON_GetObjectItemCaseSensitive(msg, "t");
        const cJSON *jD = cJSON_GetObjectItemCaseSensitive(msg, "d");
        int gop = cJSON_IsNumber(jOp) ? jOp->valueint : -1;
        if (cJSON_IsNumber(jS) && jS->valuedouble >= 0) lastSeq = (int64_t)jS->valuedouble;

        if (gop == 10) { /* Hello */
          const cJSON *hi = jD ? cJSON_GetObjectItemCaseSensitive(jD, "heartbeat_interval") : NULL;
          double ms = cJSON_IsNumber(hi) ? hi->valuedouble : 41250.0;
          if (ms < 5000.0) ms = 5000.0;
          hbIntervalSec = ms / 1000.0;
          gotHello = 1;
          nextHbAt = mono_sec() + hbIntervalSec * 0.3;
          hbAcked = 1;
          int rc = canResume ? send_resume(&conn, tok, sessionId, lastSeq, gen)
                             : send_identify(&conn, tok, gen);
          if (rc != 0) { cJSON_Delete(msg); shouldReconnect = 1; break; }
        } else if (gop == 11) { /* Heartbeat ACK */
          hbAcked = 1;
        } else if (gop == 1) { /* Immediate heartbeat request */
          (void)send_heartbeat(&conn, lastSeq, gen);
        } else if (gop == 7) { /* Reconnect */
          fprintf(stderr, "[discord] gateway requested reconnect\n");
          cJSON_Delete(msg);
          shouldReconnect = 1;
          break;
        } else if (gop == 9) { /* Invalid Session */
          int resumable = cJSON_IsTrue(jD);
          if (!resumable) { sessionId[0] = 0; resumeUrl[0] = 0; lastSeq = -1; }
          cJSON_Delete(msg);
          shouldReconnect = 1;
          for (int i = 0; i < 10 && !stopFlag && cfgGen == gen; i++) usleep(200000);
          break;
        } else if (gop == 0 && cJSON_IsString(jT)) { /* Dispatch */
          if (!strcmp(jT->valuestring, "READY") && jD) {
            const cJSON *sid = cJSON_GetObjectItemCaseSensitive(jD, "session_id");
            const cJSON *rurl = cJSON_GetObjectItemCaseSensitive(jD, "resume_gateway_url");
            if (cJSON_IsString(sid) && sid->valuestring[0]) {
              snprintf(sessionId, sizeof sessionId, "%s", sid->valuestring);
            }
            if (cJSON_IsString(rurl) && rurl->valuestring[0]) {
              snprintf(resumeUrl, sizeof resumeUrl, "%s", rurl->valuestring);
            }
            ready = 1;
            backoffSec = 3;
            lastSentVer = 0; /* force push current presence */
            lastPresSendAt = 0.0;
            set_dc_state(DC_CONNECTED);
            fprintf(stderr, "[discord] READY\n");
          } else if (!strcmp(jT->valuestring, "RESUMED")) {
            ready = 1;
            backoffSec = 3;
            lastSentVer = 0;
            lastPresSendAt = 0.0;
            set_dc_state(DC_CONNECTED);
            fprintf(stderr, "[discord] RESUMED\n");
          }
        }
        cJSON_Delete(msg);
      } else {
        free(payload);
      }
    }

    if (stopFlag && ready) {
      (void)send_presence_op3_ex(&conn, NULL, gen, 1);
    }
    free(msgBuf);
    dc_conn_close(&conn);

    if (stopFlag) break;
    if (fatalAuth) continue;
    if (shouldReconnect) {
      pthread_mutex_lock(&mu);
      int stillWant = (cfgGen == gen && cfgEnabled && cfgToken[0] && !authErr && desiredActivityJson != NULL);
      pthread_mutex_unlock(&mu);
      if (stillWant) {
        set_dc_state(DC_ERROR);
        for (int i = 0; i < backoffSec * 5 && !stopFlag && cfgGen == gen; i++) usleep(200000);
        backoffSec = backoffSec * 2;
        if (backoffSec > 30) backoffSec = 30;
      }
    }
  }
  return NULL;
}

/* ---- main-thread helpers ---------------------------------------------------------------- */
static int pref_on(const char *k, const char *def) {
  return strcmp(store_get(k, def), "false") != 0;
}

static void read_opts(DiscordFmtOpts *opt) {
  memset(opt, 0, sizeof *opt);
  opt->showPaused = pref_on("discordShowPaused", "true");
  opt->showTimestamps = pref_on("discordShowTimestamps", "true");
  opt->showArtwork = pref_on("discordShowArtwork", "true");
  opt->statusDisplayTitle = !strcmp(store_get("discordStatusDisplay", "app"), "title");
  const char *aid = store_get("discordAppId", DISCORD_DEFAULT_APP_ID);
  snprintf(opt->appId, sizeof opt->appId, "%s", (aid && *aid) ? aid : DISCORD_DEFAULT_APP_ID);
}

static void sync_worker_cfg(void) {
  const char *tok = store_get("discordToken", "");
  int en = pref_on("discordEnabled", "true");
  cachedSignedIn = (tok && tok[0] != 0);
  const char *u = store_get("discordUser", "");
  snprintf(cachedUser, sizeof cachedUser, "%s", u ? u : "");

  pthread_mutex_lock(&mu);
  int tokChanged = strcmp(cfgToken, tok ? tok : "") != 0;
  int enChanged = (cfgEnabled != en);
  if (tokChanged || enChanged) {
    snprintf(cfgToken, sizeof cfgToken, "%s", tok ? tok : "");
    cfgEnabled = en;
    if (tokChanged) __atomic_store_n(&authErr, 0, __ATOMIC_RELAXED);
    cfgGen++;
  }
  pthread_mutex_unlock(&mu);
}

static void push_presence_to_worker(int force) {
  const char *tok = store_get("discordToken", "");
  int en = pref_on("discordEnabled", "true");
  if (!en || !tok || !tok[0] || !curPb.active) {
    pthread_mutex_lock(&mu);
    if (desiredActivityJson != NULL || force) {
      free(desiredActivityJson);
      desiredActivityJson = NULL;
      desiredVer++;
    }
    pthread_mutex_unlock(&mu);
    return;
  }

  DiscordFmtOpts opt;
  read_opts(&opt);

  const char *largeAsset = "";
  const char *smallAsset = "";
  if (opt.showArtwork) {
    char artUrl[512];
    discord_pick_artwork_url(&curPb, artUrl, sizeof artUrl);
    if (artUrl[0]) largeAsset = resolve_asset(opt.appId, tok, artUrl);
    smallAsset = resolve_asset(opt.appId, tok, DISCORD_SMALL_LOGO_URL);
  }

  char *json = discord_build_activity_json(&curPb, &opt, now_epoch_ms(), largeAsset, smallAsset);
  pthread_mutex_lock(&mu);
  free(desiredActivityJson);
  desiredActivityJson = json;
  desiredVer++;
  pthread_mutex_unlock(&mu);
}

/* ---- public API ------------------------------------------------------------------------- */
void discord_init(void) {
  if (inited) return;
  inited = 1;
  stopFlag = 0;
  httpd_set_discord_handler(discord_from_phone);
  sync_worker_cfg();
  pthread_attr_t at;
  pthread_attr_init(&at);
  pthread_attr_setstacksize(&at, 256 * 1024);
  if (pthread_create(&worker, &at, discord_worker, NULL) == 0) {
    workerStarted = 1;
  }
  pthread_attr_destroy(&at);
  bump_version();
}

void discord_pump(void) {
  if (!inited) return;

  int gotCreds = 0;
  char tok[320], appId[32], user[160];
  pthread_mutex_lock(&mu);
  if (phoneGen != seenPhoneGen) {
    seenPhoneGen = phoneGen;
    snprintf(tok, sizeof tok, "%s", pendingToken);
    snprintf(appId, sizeof appId, "%s", pendingAppId);
    snprintf(user, sizeof user, "%s", pendingUser);
    gotCreds = 1;
  }
  pthread_mutex_unlock(&mu);

  if (gotCreds) {
    const char *oldApp = store_get("discordAppId", DISCORD_DEFAULT_APP_ID);
    if (strcmp(oldApp, appId) != 0) clear_asset_cache();
    store_set("discordToken", tok);
    store_set("discordAppId", appId);
    store_set("discordUser", user);
    store_flush();
    __atomic_store_n(&authErr, 0, __ATOMIC_RELAXED);
    sync_worker_cfg();
    if (curPb.active) push_presence_to_worker(1);
    __atomic_add_fetch(&dcCredVersion, 1, __ATOMIC_RELAXED);
    bump_version();
  }

  if (testUntilMono > 0.0 && mono_sec() >= testUntilMono) {
    testUntilMono = 0.0;
    if (!strcmp(curPb.mediaId, "__dc_test__")) {
      discord_clear_playback();
    }
  }
}

void discord_shutdown(void) {
  if (!inited) return;
  inited = 0;
  stopFlag = 1;
  pthread_mutex_lock(&mu);
  free(desiredActivityJson);
  desiredActivityJson = NULL;
  desiredVer++;
  cfgGen++;
  pthread_mutex_unlock(&mu);
  if (workerStarted) {
    pthread_join(worker, NULL);
    workerStarted = 0;
  }
}

void discord_set_playback(const DiscordPlayback *pb) {
  if (!pb || !pb->active) {
    discord_clear_playback();
    return;
  }
  double now = mono_sec();
  /* cancel test mode when real playback starts */
  if (strcmp(pb->mediaId, "__dc_test__") != 0) testUntilMono = 0.0;

  int same = (curPb.active == pb->active &&
              curPb.isEpisode == pb->isEpisode &&
              curPb.isPaused == pb->isPaused &&
              curPb.isLive == pb->isLive &&
              curPb.year == pb->year &&
              curPb.season == pb->season &&
              curPb.episode == pb->episode &&
              fabsf(curPb.speed - pb->speed) < 0.01f &&
              !strcmp(curPb.mediaId, pb->mediaId) &&
              !strcmp(curPb.title, pb->title) &&
              !strcmp(curPb.seriesName, pb->seriesName) &&
              !strcmp(curPb.epTitle, pb->epTitle) &&
              !strcmp(curPb.posterUrl, pb->posterUrl) &&
              !strcmp(curPb.imdbId, pb->imdbId));
  if (same) {
    double expectedPos = curPb.isPaused ? curPb.posSec : curPb.posSec + (now - lastPbSentMono) * (curPb.speed > 0.1f ? curPb.speed : 1.0);
    if (fabs(pb->posSec - expectedPos) < 5.0 && fabs(pb->durSec - curPb.durSec) < 2.0) {
      return;
    }
  }
  curPb = *pb;
  lastPbSentMono = now;
  push_presence_to_worker(0);
}

void discord_clear_playback(void) {
  testUntilMono = 0.0;
  if (!curPb.active) return;
  memset(&curPb, 0, sizeof curPb);
  lastPbSentMono = 0.0;
  push_presence_to_worker(0);
}

void discord_send_test(void) {
  if (!discord_signed_in()) return;
  DiscordPlayback pb;
  memset(&pb, 0, sizeof pb);
  pb.active = 1;
  pb.isEpisode = 0;
  pb.isPaused = 0;
  pb.isLive = 0;
  pb.posSec = 0.0;
  pb.durSec = 30.0;
  pb.speed = 1.0f;
  snprintf(pb.mediaId, sizeof pb.mediaId, "__dc_test__");
  snprintf(pb.title, sizeof pb.title, "Jellyfin Origin");
  curPb = pb;
  lastPbSentMono = mono_sec();
  testUntilMono = lastPbSentMono + 30.0;
  push_presence_to_worker(1);
}

void discord_sign_out(void) {
  store_set("discordToken", "");
  store_set("discordUser", "");
  store_flush();
  __atomic_store_n(&authErr, 0, __ATOMIC_RELAXED);
  clear_asset_cache();
  testUntilMono = 0.0;
  memset(&curPb, 0, sizeof curPb);
  sync_worker_cfg();
  push_presence_to_worker(1);
  bump_version();
}

void discord_config_changed(void) {
  sync_worker_cfg();
  if (curPb.active) push_presence_to_worker(1);
  bump_version();
}

int discord_signed_in(void) {
  return cachedSignedIn;
}

const char *discord_user_name(void) {
  return cachedUser;
}

void discord_status_text(char *out, size_t cap) {
  if (!cap) return;
  if (!cachedSignedIn) {
    snprintf(out, cap, "Not signed in");
    return;
  }
  const char *who = cachedUser[0] ? cachedUser : "Signed in";
  if (!pref_on("discordEnabled", "true")) {
    snprintf(out, cap, "%s \xc2\xb7 Disabled", who);
    return;
  }
  int st = __atomic_load_n(&dcState, __ATOMIC_RELAXED);
  const char *label = "Idle";
  switch (st) {
    case DC_OFF:        label = "Off"; break;
    case DC_IDLE:       label = "Idle"; break;
    case DC_CONNECTING: label = "Connecting\xe2\x80\xa6"; break;
    case DC_CONNECTED:  label = "Connected"; break;
    case DC_AUTH_ERR:   label = "Invalid token"; break;
    case DC_ERROR:      label = "Retrying\xe2\x80\xa6"; break;
  }
  snprintf(out, cap, "%s \xc2\xb7 %s", who, label);
}

unsigned discord_version(void) {
  return __atomic_load_n(&dcVersion, __ATOMIC_RELAXED);
}

unsigned discord_cred_version(void) {
  return __atomic_load_n(&dcCredVersion, __ATOMIC_RELAXED);
}

#endif /* !DISCORD_UNIT_TEST */
