/* Jellyfin WebSocket client for server-pushed notifications (Admin Dashboard Send Message). */
#include "core/jellyfin.h"
#include "core/app.h"
#include "core/net.h"
#include "core/sbrand.h"
#include "core/stremio.h"
#include "core/syncplay.h"
#include "core/update.h"
#include "cJSON.h"

#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#ifdef MSG_NOSIGNAL
#define WS_SEND_FLAGS MSG_NOSIGNAL
#else
#define WS_SEND_FLAGS 0
#endif

#define WS_MSG_CAP 8
#define WS_TEXT_MAX 512
#define WS_FRAME_MAX 65536

typedef struct {
  char badge[64];
  char text[WS_TEXT_MAX];
  int timeoutMs;
} WsToast;

/* ---- dynamic OpenSSL loader for wss:// (mirrors libcurl's TV TLS) ------------------------ */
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
    fprintf(stderr, "[jf-ws] OpenSSL not available for wss://\n");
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

/* ---- shared state between main thread and WebSocket worker ------------------------------ */
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t worker;
static int started = 0;
static volatile int stopFlag = 0;

static char cfgServer[512];
static char cfgToken[256];
static char cfgDevice[128];
static unsigned cfgGen = 0;

static volatile unsigned connEpoch = 0;
static unsigned capSentEpoch = 0;

static WsToast msgQ[WS_MSG_CAP];
static int msgHead = 0, msgTail = 0, msgCount = 0;

#define WS_SP_CAP 16
typedef struct {
  char msgType[48];
  char *json;
} WsSpMsg;
static WsSpMsg spQ[WS_SP_CAP];
static int spHead = 0, spTail = 0, spCount = 0;

static void copy_str_s(char *dst, size_t cap, const char *src) {
  if (!cap) return;
  if (!src) { dst[0] = 0; return; }
  snprintf(dst, cap, "%s", src);
}

static double mono_sec(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec / 1e9;
}

static void url_enc(const char *s, char *out, size_t cap) {
  size_t k = 0;
  for (; s && *s && k + 4 < cap; s++) {
    unsigned char c = (unsigned char)*s;
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out[k++] = (char)c;
    } else {
      k += (size_t)snprintf(out + k, cap - k, "%%%02X", c);
    }
  }
  if (cap) out[k] = 0;
}

static void b64_enc(const unsigned char *in, size_t len, char *out) {
  static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < len; i += 3) {
    unsigned v = ((unsigned)in[i] << 16) | (i + 1 < len ? (unsigned)in[i + 1] << 8 : 0) | (i + 2 < len ? in[i + 2] : 0);
    out[o++] = T[(v >> 18) & 63];
    out[o++] = T[(v >> 12) & 63];
    out[o++] = i + 1 < len ? T[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < len ? T[v & 63] : '=';
  }
  out[o] = 0;
}

/* ---- socket + optional TLS transport ---------------------------------------------------- */
typedef struct {
  int fd;
  SSL_CTX *ctx;
  SSL *ssl;
} WsConn;

static void ws_close(WsConn *c) {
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

static int wait_fd(int fd, short events, int timeoutMs, unsigned gen) {
  int left = timeoutMs;
  while (left > 0) {
    if (stopFlag || cfgGen != gen) return -2;
    int slice = left > 250 ? 250 : left;
    struct pollfd pfd = { fd, events, 0 };
    int r = poll(&pfd, 1, slice);
    if (r > 0) return (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) && !(pfd.revents & events) ? -1 : 1;
    if (r < 0 && errno != EINTR) return -1;
    left -= slice;
  }
  return 0;
}

static int parse_url(const char *url, int *isTls, char *host, size_t hcap, char *port, size_t pcap, char *path, size_t pathCap) {
  if (!url || !*url) return 0;
  const char *p = url;
  *isTls = 0;
  if (!strncasecmp(p, "https://", 8)) { *isTls = 1; p += 8; }
  else if (!strncasecmp(p, "http://", 7)) { p += 7; }
  else return 0;

  const char *slash = strchr(p, '/');
  const char *hpEnd = slash ? slash : p + strlen(p);
  if (hpEnd <= p) return 0;

  if (slash && pathCap > 0) {
    copy_str_s(path, pathCap, slash);
    size_t pl = strlen(path);
    while (pl > 0 && path[pl - 1] == '/') path[--pl] = 0;
  } else if (pathCap > 0) {
    path[0] = 0;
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
    copy_str_s(port, pcap, *isTls ? "443" : "80");
  }
  return 1;
}

static int ws_raw_write_all(WsConn *c, const void *buf, size_t len, unsigned gen) {
  const unsigned char *p = buf;
  size_t sent = 0;
  while (sent < len) {
    if (stopFlag || cfgGen != gen) return -1;
    if (c->ssl) {
      int n = ssl_api.write(c->ssl, p + sent, (int)(len - sent));
      if (n > 0) { sent += (size_t)n; continue; }
      int err = ssl_api.get_error(c->ssl, n);
      if (err == 2 || err == 3) {
        if (wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, 5000, gen) <= 0) return -1;
        continue;
      }
      return -1;
    } else {
      ssize_t n = send(c->fd, p + sent, len - sent, WS_SEND_FLAGS);
      if (n > 0) { sent += (size_t)n; continue; }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
        if (wait_fd(c->fd, POLLOUT, 5000, gen) <= 0) return -1;
        continue;
      }
      return -1;
    }
  }
  return 0;
}

static int ws_raw_read_some(WsConn *c, void *buf, size_t cap, int timeoutMs, unsigned gen) {
  for (;;) {
    if (stopFlag || cfgGen != gen) return -2;
    if (c->ssl) {
      int n = ssl_api.read(c->ssl, buf, (int)cap);
      if (n > 0) return n;
      if (n == 0) return 0;
      int err = ssl_api.get_error(c->ssl, n);
      if (err == 2 || err == 3) {
        int wr = wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, timeoutMs, gen);
        if (wr == 0) return -3; /* timeout */
        if (wr < 0) return wr;
        continue;
      }
      return -1;
    } else {
      ssize_t n = recv(c->fd, buf, cap, 0);
      if (n > 0) return (int)n;
      if (n == 0) return 0;
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) {
        int wr = wait_fd(c->fd, POLLIN, timeoutMs, gen);
        if (wr == 0) return -3;
        if (wr < 0) return wr;
        continue;
      }
      return -1;
    }
  }
}

static int ws_read_exact(WsConn *c, unsigned char *buf, size_t need, int timeoutMs, unsigned gen) {
  size_t got = 0;
  while (got < need) {
    int n = ws_raw_read_some(c, buf + got, need - got, timeoutMs, gen);
    if (n <= 0) return n == -3 && got == 0 ? -3 : -1;
    got += (size_t)n;
  }
  return 1;
}

static int ws_send_frame(WsConn *c, unsigned char opcode, const unsigned char *data, size_t len, unsigned gen) {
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
  unsigned char mask[4] = { 0x3a, 0x71, 0x9c, 0x45 };
  sb_random(mask, sizeof mask);
  memcpy(hdr + hl, mask, 4);
  hl += 4;

  unsigned char *frame = malloc(hl + len);
  if (!frame) return -1;
  memcpy(frame, hdr, hl);
  for (size_t i = 0; i < len; i++) frame[hl + i] = data[i] ^ mask[i & 3];
  int rc = ws_raw_write_all(c, frame, hl + len, gen);
  free(frame);
  return rc;
}

static int ws_connect(WsConn *c, const char *server, const char *token, const char *deviceId, unsigned gen) {
  memset(c, 0, sizeof *c);
  c->fd = -1;

  int isTls = 0;
  char host[256], port[16], basePath[256];
  if (!parse_url(server, &isTls, host, sizeof host, port, sizeof port, basePath, sizeof basePath)) return -1;
  if (isTls && !load_openssl()) return -1;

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
      if (wait_fd(fd, POLLOUT, 5000, gen) <= 0) { close(fd); continue; }
      int soerr = 0;
      socklen_t sl = sizeof soerr;
      if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) != 0 || soerr != 0) { close(fd); continue; }
    }
    c->fd = fd;
    break;
  }
  freeaddrinfo(res);
  if (c->fd < 0) return -1;

  if (isTls) {
    const SSL_METHOD *meth = ssl_api.tls_client_method ? ssl_api.tls_client_method() : ssl_api.sslv23_client_method();
    c->ctx = meth ? ssl_api.ctx_new(meth) : NULL;
    c->ssl = c->ctx ? ssl_api.ssl_new(c->ctx) : NULL;
    if (!c->ssl || !ssl_api.set_fd(c->ssl, c->fd)) { ws_close(c); return -1; }
    if (ssl_api.ctrl) ssl_api.ctrl(c->ssl, 55 /* SSL_CTRL_SET_TLSEXT_HOSTNAME */, 0 /* TLSEXT_NAMETYPE_host_name */, host);
    for (;;) {
      int rc = ssl_api.connect(c->ssl);
      if (rc == 1) break;
      int err = ssl_api.get_error(c->ssl, rc);
      if (err == 2 || err == 3) {
        if (wait_fd(c->fd, err == 2 ? POLLIN : POLLOUT, 5000, gen) <= 0) { ws_close(c); return -1; }
        continue;
      }
      ws_close(c);
      return -1;
    }
  }

  unsigned char rnd[16];
  sb_random(rnd, sizeof rnd);
  char wsKey[32];
  b64_enc(rnd, sizeof rnd, wsKey);

  char tokEnc[512], devEnc[256], req[2048];
  url_enc(token, tokEnc, sizeof tokEnc);
  url_enc(deviceId, devEnc, sizeof devEnc);
  int showPort = (isTls && strcmp(port, "443")) || (!isTls && strcmp(port, "80"));
  const char *ver = update_current();
  if (!ver || !*ver) ver = "0.5.0";
  int rn = snprintf(req, sizeof req,
                    "GET %s/socket?api_key=%s&deviceId=%s HTTP/1.1\r\n"
                    "Host: %s%s%s\r\n"
                    "Authorization: MediaBrowser Client=\"Jellyfin Origin\", Device=\"LG webOS TV\", DeviceId=\"%s\", Version=\"%s\", Token=\"%s\"\r\n"
                    "X-Emby-Token: %s\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    "Sec-WebSocket-Key: %s\r\n"
                    "Sec-WebSocket-Version: 13\r\n\r\n",
                    basePath, tokEnc, devEnc,
                    host, showPort ? ":" : "", showPort ? port : "",
                    deviceId, ver, token, token,
                    wsKey);
  if (rn <= 0 || rn >= (int)sizeof req || ws_raw_write_all(c, req, (size_t)rn, gen) < 0) {
    ws_close(c);
    return -1;
  }

  char hdrBuf[2048];
  size_t hn = 0;
  double deadline = mono_sec() + 5.0;
  while (hn + 1 < sizeof hdrBuf) {
    int leftMs = (int)((deadline - mono_sec()) * 1000.0);
    if (leftMs <= 0) { ws_close(c); return -1; }
    int n = ws_raw_read_some(c, hdrBuf + hn, 1, leftMs, gen);
    if (n <= 0) { ws_close(c); return -1; }
    hn += (size_t)n;
    hdrBuf[hn] = 0;
    if (hn >= 4 && !memcmp(hdrBuf + hn - 4, "\r\n\r\n", 4)) break;
  }
  if (!strstr(hdrBuf, " 101 ")) {
    fprintf(stderr, "[jf-ws] upgrade failed: %.80s\n", hdrBuf);
    ws_close(c);
    return -1;
  }
  return 0;
}

static void queue_toast(const char *header, const char *text, int timeoutMs) {
  WsToast t;
  memset(&t, 0, sizeof t);
  if (timeoutMs < 2500) timeoutMs = timeoutMs <= 0 ? 5000 : 2500;
  if (timeoutMs > 15000) timeoutMs = 15000;
  t.timeoutMs = timeoutMs;

  if (header && *header && text && *text) {
    if (strlen(header) <= 28) {
      copy_str_s(t.badge, sizeof t.badge, header);
      copy_str_s(t.text, sizeof t.text, text);
    } else {
      copy_str_s(t.badge, sizeof t.badge, "Jellyfin");
      snprintf(t.text, sizeof t.text, "%s: %s", header, text);
    }
  } else {
    copy_str_s(t.badge, sizeof t.badge, "Jellyfin");
    copy_str_s(t.text, sizeof t.text, (text && *text) ? text : (header ? header : ""));
  }
  if (!t.text[0]) return;

  pthread_mutex_lock(&mu);
  if (msgCount == WS_MSG_CAP) {
    msgHead = (msgHead + 1) % WS_MSG_CAP;
    msgCount--;
  }
  msgQ[msgTail] = t;
  msgTail = (msgTail + 1) % WS_MSG_CAP;
  msgCount++;
  pthread_mutex_unlock(&mu);
}

static void queue_sp(const char *mt, const char *jsonText) {
  if (!mt || !jsonText) return;
  char *dup = strdup(jsonText);
  if (!dup) return;
  WsSpMsg m;
  memset(&m, 0, sizeof m);
  copy_str_s(m.msgType, sizeof m.msgType, mt);
  m.json = dup;
  pthread_mutex_lock(&mu);
  if (spCount == WS_SP_CAP) {
    free(spQ[spHead].json);
    spQ[spHead].json = NULL;
    spHead = (spHead + 1) % WS_SP_CAP;
    spCount--;
  }
  spQ[spTail] = m;
  spTail = (spTail + 1) % WS_SP_CAP;
  spCount++;
  pthread_mutex_unlock(&mu);
}

static const char *obj_str_ci(const cJSON *obj, const char *k1, const char *k2) {
  if (!cJSON_IsObject(obj)) return "";
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(obj, k1);
  if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
  if (k2) {
    v = cJSON_GetObjectItemCaseSensitive(obj, k2);
    if (cJSON_IsString(v) && v->valuestring) return v->valuestring;
  }
  return "";
}

static void handle_ws_text(WsConn *c, const char *jsonText, int *keepAliveSec, unsigned gen) {
  cJSON *j = cJSON_Parse(jsonText);
  if (!j) return;

  const char *mt = obj_str_ci(j, "MessageType", "messageType");
  if (!strcasecmp(mt, "ForceKeepAlive")) {
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "Data");
    int srvSec = cJSON_IsNumber(d) ? (int)d->valuedouble : 0;
    if (srvSec > 0) {
      int half = srvSec / 2;
      if (half < 15) half = 15;
      if (half > 60) half = 60;
      *keepAliveSec = half;
    }
    const char ka[] = "{\"MessageType\":\"KeepAlive\"}";
    ws_send_frame(c, 0x1, (const unsigned char *)ka, sizeof ka - 1, gen);
  } else if (!strcasecmp(mt, "KeepAlive")) {
    const char ka[] = "{\"MessageType\":\"KeepAlive\"}";
    ws_send_frame(c, 0x1, (const unsigned char *)ka, sizeof ka - 1, gen);
  } else if (!strcasecmp(mt, "GeneralCommand")) {
    const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "Data");
    const char *name = obj_str_ci(d, "Name", "name");
    if (!strcasecmp(name, "DisplayMessage")) {
      const cJSON *args = cJSON_GetObjectItemCaseSensitive(d, "Arguments");
      const char *hdr = obj_str_ci(args, "Header", "header");
      const char *txt = obj_str_ci(args, "Text", "text");
      const cJSON *tm = args ? cJSON_GetObjectItemCaseSensitive(args, "TimeoutMs") : NULL;
      if (!tm && args) tm = cJSON_GetObjectItemCaseSensitive(args, "timeoutMs");
      int ms = 5000;
      if (cJSON_IsNumber(tm)) ms = (int)tm->valuedouble;
      else if (cJSON_IsString(tm) && tm->valuestring) ms = atoi(tm->valuestring);
      fprintf(stderr, "[jf-ws] DisplayMessage hdr=\"%s\" txt=\"%s\" (%d ms)\n", hdr, txt, ms);
      queue_toast(hdr, txt, ms);
    }
  } else if (!strcasecmp(mt, "SyncPlayCommand") || !strcasecmp(mt, "SyncPlayGroupUpdate")) {
    queue_sp(mt, jsonText);
  }
  cJSON_Delete(j);
}

static void sleep_interruptible(int ms, unsigned gen) {
  int left = ms;
  while (left > 0 && !stopFlag && cfgGen == gen) {
    int s = left > 200 ? 200 : left;
    usleep((useconds_t)s * 1000u);
    left -= s;
  }
}

static void *ws_thread(void *arg) {
  (void)arg;
  signal(SIGPIPE, SIG_IGN);
  int backoffMs = 3000;

  while (!stopFlag) {
    char srv[512], tok[256], dev[128];
    pthread_mutex_lock(&mu);
    unsigned gen = cfgGen;
    copy_str_s(srv, sizeof srv, cfgServer);
    copy_str_s(tok, sizeof tok, cfgToken);
    copy_str_s(dev, sizeof dev, cfgDevice);
    pthread_mutex_unlock(&mu);

    if (!srv[0] || !tok[0] || !dev[0]) {
      sleep_interruptible(500, gen);
      continue;
    }

    WsConn c;
    if (ws_connect(&c, srv, tok, dev, gen) != 0) {
      sleep_interruptible(backoffMs, gen);
      backoffMs = backoffMs == 3000 ? 5000 : 10000;
      continue;
    }

    backoffMs = 3000;
    connEpoch++;
    fprintf(stderr, "[jf-ws] connected to %s (device %s)\n", srv, dev);

    int keepAliveSec = 30;
    double lastKa = mono_sec();
    char *msgBuf = NULL;
    size_t msgLen = 0;
    int msgOp = 0;

    while (!stopFlag && cfgGen == gen) {
      double now = mono_sec();
      if (now - lastKa >= keepAliveSec) {
        const char ka[] = "{\"MessageType\":\"KeepAlive\"}";
        if (ws_send_frame(&c, 0x1, (const unsigned char *)ka, sizeof ka - 1, gen) < 0) break;
        lastKa = now;
      }

      unsigned char hdr2[2];
      int rr = ws_read_exact(&c, hdr2, 2, 500, gen);
      if (rr == -3) continue; /* timeout: check stop/cfg/keepalive */
      if (rr <= 0) break;

      int fin = (hdr2[0] & 0x80) != 0;
      int op = hdr2[0] & 0x0f;
      int masked = (hdr2[1] & 0x80) != 0;
      uint64_t plen = hdr2[1] & 0x7f;

      if (plen == 126) {
        unsigned char ext[2];
        if (ws_read_exact(&c, ext, 2, 5000, gen) <= 0) break;
        plen = ((uint64_t)ext[0] << 8) | ext[1];
      } else if (plen == 127) {
        unsigned char ext[8];
        if (ws_read_exact(&c, ext, 8, 5000, gen) <= 0) break;
        plen = 0;
        for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
      }

      unsigned char mkey[4] = { 0 };
      if (masked && ws_read_exact(&c, mkey, 4, 5000, gen) <= 0) break;

      if (plen > WS_FRAME_MAX) {
        fprintf(stderr, "[jf-ws] frame too big (%llu), reconnecting\n", (unsigned long long)plen);
        break;
      }

      unsigned char *payload = plen ? malloc((size_t)plen + 1) : NULL;
      if (plen && !payload) break;
      if (plen && ws_read_exact(&c, payload, (size_t)plen, 5000, gen) <= 0) {
        free(payload);
        break;
      }
      if (masked) {
        for (size_t i = 0; i < (size_t)plen; i++) payload[i] ^= mkey[i & 3];
      }
      if (payload) payload[plen] = 0;

      if (op == 0x8) { /* Close */
        free(payload);
        break;
      } else if (op == 0x9) { /* Ping -> Pong */
        ws_send_frame(&c, 0xA, payload ? payload : (const unsigned char *)"", (size_t)plen, gen);
        free(payload);
        continue;
      } else if (op == 0xA) { /* Pong */
        free(payload);
        continue;
      } else if (op == 0x1 || op == 0x2 || op == 0x0) {
        if (op != 0x0) {
          free(msgBuf);
          msgBuf = NULL;
          msgLen = 0;
          msgOp = op;
        }
        if (plen > 0) {
          if (msgLen + (size_t)plen > WS_FRAME_MAX) {
            free(payload);
            break;
          }
          char *nb = realloc(msgBuf, msgLen + (size_t)plen + 1);
          if (!nb) { free(payload); break; }
          msgBuf = nb;
          memcpy(msgBuf + msgLen, payload, (size_t)plen);
          msgLen += (size_t)plen;
          msgBuf[msgLen] = 0;
        }
        free(payload);
        if (fin && msgOp == 0x1 && msgBuf) {
          handle_ws_text(&c, msgBuf, &keepAliveSec, gen);
          free(msgBuf);
          msgBuf = NULL;
          msgLen = 0;
        }
      } else {
        free(payload);
      }
    }

    free(msgBuf);
    ws_close(&c);
    fprintf(stderr, "[jf-ws] disconnected\n");
    if (!stopFlag && cfgGen == gen) sleep_interruptible(backoffMs, gen);
  }
  return NULL;
}

static void post_capabilities(void) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_auth_key()) return;
  char url[600], hdr[512];
  snprintf(url, sizeof url, "%s/Sessions/Capabilities/Full", srv);
  jf_auth_header(hdr, sizeof hdr);
  const char *body =
    "{\"PlayableMediaTypes\":[\"Video\"],"
    "\"SupportedCommands\":[\"DisplayMessage\"],"
    "\"SupportsMediaControl\":true,"
    "\"SupportsPersistentIdentifier\":true}";
  net_post_hdr_t(url, body, "application/json", hdr, 8000, NULL, NULL);
}

void jf_ws_pump(void) {
  if (!started) {
    started = 1;
    stopFlag = 0;
    if (pthread_create(&worker, NULL, ws_thread, NULL) != 0) started = 0;
  }

  const char *srv = jf_server_url();
  const char *tok = sb_signed_in() ? sb_auth_key() : NULL;
  const char *dev = jf_device_id();
  if (!tok) tok = "";

  pthread_mutex_lock(&mu);
  if (strcmp(cfgServer, srv) || strcmp(cfgToken, tok) || strcmp(cfgDevice, dev)) {
    copy_str_s(cfgServer, sizeof cfgServer, srv);
    copy_str_s(cfgToken, sizeof cfgToken, tok);
    copy_str_s(cfgDevice, sizeof cfgDevice, dev);
    cfgGen++;
  }

  WsToast out[WS_MSG_CAP];
  int nout = 0;
  while (msgCount > 0 && nout < WS_MSG_CAP) {
    out[nout++] = msgQ[msgHead];
    msgHead = (msgHead + 1) % WS_MSG_CAP;
    msgCount--;
  }
  WsSpMsg spOut[WS_SP_CAP];
  int nsp = 0;
  while (spCount > 0 && nsp < WS_SP_CAP) {
    spOut[nsp++] = spQ[spHead];
    spQ[spHead].json = NULL;
    spHead = (spHead + 1) % WS_SP_CAP;
    spCount--;
  }
  pthread_mutex_unlock(&mu);

  unsigned ep = connEpoch;
  if (ep != capSentEpoch && srv[0] && tok[0]) {
    capSentEpoch = ep;
    post_capabilities();
  }

  for (int i = 0; i < nout; i++) {
    app_activity();
    toast(out[i].text, out[i].timeoutMs, out[i].badge[0] ? out[i].badge : "Jellyfin");
  }
  for (int i = 0; i < nsp; i++) {
    cJSON *j = cJSON_Parse(spOut[i].json);
    if (j) {
      const cJSON *d = cJSON_GetObjectItemCaseSensitive(j, "Data");
      if (!d) d = cJSON_GetObjectItemCaseSensitive(j, "data");
      syncplay_on_ws(spOut[i].msgType, d);
      cJSON_Delete(j);
    }
    free(spOut[i].json);
  }
}

void jf_ws_stop(void) {
  if (!started) return;
  stopFlag = 1;
  pthread_join(worker, NULL);
  started = 0;
  pthread_mutex_lock(&mu);
  while (spCount > 0) {
    free(spQ[spHead].json);
    spQ[spHead].json = NULL;
    spHead = (spHead + 1) % WS_SP_CAP;
    spCount--;
  }
  pthread_mutex_unlock(&mu);
}
