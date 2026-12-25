/* Jellyfin SyncPlay group management and synchronized playback client. */
#include "core/syncplay.h"
#include "core/jellyfin.h"
#include "core/stremio.h"
#include "core/net.h"
#include "core/json.h"
#include "core/app.h"
#include "core/i18n.h"
#include "screens/player.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <time.h>

#define SP_MAX_GROUPS 16
#define SP_TICKS_PER_SEC 10000000.0

static struct {
  int inGroup;
  char groupId[64];
  char groupName[128];
  char state[32];
  char participants[16][64];
  int nParticipants;

  char playlistItemId[64];
  char currentItemId[SB_ID];

  char pendingQueueItemId[SB_ID];
  double pendingQueuePos;

  SpGroup groups[SP_MAX_GROUPS];
  int nGroups;
  int groupsLoading;

  unsigned ver;
  int applyingRemote;

  int hasPendingCmd;
  int pendingCmd;       /* 1 pause, 2 unpause, 3 seek, 4 stop */
  double pendingPosSec;
  double pendingExecAt;

  double lastPingSentAt;
  double pingReqStart;
  int pingInFlight;
  int measuredPingMs;

  unsigned itemFetchTok;
  char itemFetchId[SB_ID];
  double itemFetchPosSec;
} SP = {
  .measuredPingMs = 50
};

static void copy_s(char *dst, size_t cap, const char *src) {
  if (!cap) return;
  if (!src) { dst[0] = 0; return; }
  snprintf(dst, cap, "%s", src);
}

static void bump_ver(void) {
  SP.ver++;
}

static void format_utc_iso(char *out, size_t cap) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  time_t sec = tv.tv_sec;
  struct tm tm;
  gmtime_r(&sec, &tm);
  int ms = (int)(tv.tv_usec / 1000);
  snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ",
           tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec, ms);
}

static double parse_utc_iso(const char *s) {
  if (!s || !*s) return 0;
  struct tm tm;
  memset(&tm, 0, sizeof tm);
  int y, m, d, H, M, S;
  if (sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &m, &d, &H, &M, &S) != 6) return 0;
  tm.tm_year = y - 1900;
  tm.tm_mon = m - 1;
  tm.tm_mday = d;
  tm.tm_hour = H;
  tm.tm_min = M;
  tm.tm_sec = S;
  double base = (double)timegm(&tm);
  const char *dot = strchr(s, '.');
  double frac = 0;
  if (dot) {
    dot++;
    double div = 10.0;
    while (isdigit((unsigned char)*dot) && div <= 1e7) {
      frac += (*dot - '0') / div;
      div *= 10.0;
      dot++;
    }
  }
  return base + frac;
}

static void post_sp_json(const char *endpoint, const char *jsonBody, NetCb cb, void *ud) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_signed_in() || !sb_auth_key()) return;
  char url[600], hdr[512];
  snprintf(url, sizeof url, "%s%s", srv, endpoint);
  jf_auth_header(hdr, sizeof hdr);
  net_post_hdr_t(url, jsonBody ? jsonBody : "{}", "application/json", hdr, 10000, cb, ud);
}

static void post_sp_cjson(const char *endpoint, cJSON *obj, NetCb cb, void *ud) {
  char *s = cJSON_PrintUnformatted(obj);
  cJSON_Delete(obj);
  if (!s) return;
  post_sp_json(endpoint, s, cb, ud);
  free(s);
}

static void clear_group(void) {
  int was = SP.inGroup;
  SP.inGroup = 0;
  SP.groupId[0] = 0;
  SP.groupName[0] = 0;
  SP.state[0] = 0;
  SP.nParticipants = 0;
  SP.playlistItemId[0] = 0;
  SP.currentItemId[0] = 0;
  SP.pendingQueueItemId[0] = 0;
  SP.pendingQueuePos = 0;
  SP.hasPendingCmd = 0;
  SP.itemFetchTok++;
  if (was) bump_ver();
}

static void fill_group_from_dto(SpGroup *dst, const cJSON *j) {
  memset(dst, 0, sizeof *dst);
  copy_s(dst->groupId, sizeof dst->groupId, js_str(j, "GroupId", ""));
  copy_s(dst->groupName, sizeof dst->groupName, js_str(j, "GroupName", ""));
  copy_s(dst->state, sizeof dst->state, js_str(j, "State", "Idle"));
  const cJSON *parts = js_arr(j, "Participants"), *p;
  if (parts) {
    cJSON_ArrayForEach(p, parts) {
      if (SP_MAX_GROUPS && dst->nParticipants < 16 && cJSON_IsString(p) && p->valuestring) {
        copy_s(dst->participants[dst->nParticipants++], 64, p->valuestring);
      }
    }
  }
}

static void on_list_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  (void)ud;
  SP.groupsLoading = 0;
  if (st >= 200 && st < 300 && body) {
    cJSON *j = net_json(body);
    if (cJSON_IsArray(j)) {
      SP.nGroups = 0;
      const cJSON *g;
      cJSON_ArrayForEach(g, j) {
        if (SP.nGroups >= SP_MAX_GROUPS) break;
        const char *gid = js_str(g, "GroupId", "");
        if (!*gid) continue;
        fill_group_from_dto(&SP.groups[SP.nGroups++], g);
      }
    }
    net_json_free(j);
  }
  bump_ver();
}

static void on_ping_done(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body;
  (void)len;
  (void)ud;
  SP.pingInFlight = 0;
  if (st >= 200 && st < 300) {
    int rtt = (int)((app_now() - SP.pingReqStart) * 1000.0);
    if (rtt < 1) rtt = 1;
    if (rtt > 5000) rtt = 5000;
    SP.measuredPingMs = rtt;
  }
}

static void on_simple_sp_cb(int st, const unsigned char *body, size_t len, void *ud) {
  (void)body;
  (void)len;
  const char *op = ud;
  if (st < 200 || st >= 300) {
    fprintf(stderr, "[syncplay] %s failed (HTTP %d)\n", op ? op : "request", st);
    if (st == 0 || st >= 400) toast(T("SyncPlay request failed"), 2200, "SyncPlay");
  }
}

typedef struct {
  unsigned tok;
  char itemId[SB_ID];
  double startSec;
} ItemFetchCtx;

static void on_item_info(int st, const unsigned char *body, size_t len, void *ud) {
  (void)len;
  ItemFetchCtx *ctx = ud;
  if (!ctx) return;
  if (ctx->tok != SP.itemFetchTok || !SP.inGroup) {
    free(ctx);
    return;
  }
  if (st >= 200 && st < 300 && body) {
    cJSON *j = net_json(body);
    if (j) {
      const char *jtype = js_str(j, "Type", "");
      int isEp = !strcasecmp(jtype, "Episode");
      const char *sid = js_str(j, "SeriesId", "");
      const char *type = isEp ? "series" : "movie";
      const char *parentId = (isEp && *sid) ? sid : ctx->itemId;
      fprintf(stderr, "[syncplay] PlayQueue opening %s id=%s vid=%s at %.1f s\n",
              type, parentId, ctx->itemId, ctx->startSec);
      SP.applyingRemote = 1;
      player_cast_best(type, parentId, ctx->itemId, ctx->startSec);
      SP.applyingRemote = 0;
      net_json_free(j);
    }
  } else {
    fprintf(stderr, "[syncplay] failed to fetch item %s (HTTP %d)\n", ctx->itemId, st);
    toast(T("SyncPlay couldn\xe2\x80\x99t load item"), 2500, "SyncPlay");
  }
  free(ctx);
}

/* ---- public queries --------------------------------------------------------------------- */
int syncplay_in_group(void) { return SP.inGroup; }
const char *syncplay_group_id(void) { return SP.groupId; }
const char *syncplay_group_name(void) { return SP.groupName; }
const char *syncplay_group_state(void) { return SP.state[0] ? SP.state : "Idle"; }

int syncplay_participants(char (*out)[64], int max) {
  int n = SP.nParticipants < max ? SP.nParticipants : max;
  for (int i = 0; i < n; i++) copy_s(out[i], 64, SP.participants[i]);
  return n;
}

int syncplay_groups(SpGroup *out, int max) {
  int n = SP.nGroups < max ? SP.nGroups : max;
  for (int i = 0; i < n; i++) out[i] = SP.groups[i];
  return n;
}

int syncplay_groups_loading(void) { return SP.groupsLoading; }
unsigned syncplay_version(void) { return SP.ver; }
int syncplay_is_remote(void) { return SP.applyingRemote; }

int syncplay_matches_queue(const char *itemId) {
  return SP.inGroup && itemId && *itemId && SP.currentItemId[0] && !strcmp(itemId, SP.currentItemId);
}

/* ---- REST actions ----------------------------------------------------------------------- */
void syncplay_refresh_groups(void) {
  const char *srv = jf_server_url();
  if (!srv[0] || !sb_signed_in() || !sb_auth_key()) return;
  char url[600], hdr[512];
  snprintf(url, sizeof url, "%s/SyncPlay/List", srv);
  jf_auth_header(hdr, sizeof hdr);
  SP.groupsLoading = 1;
  bump_ver();
  net_get_hdr(url, hdr, on_list_done, NULL);
}

void syncplay_create(const char *groupName, const char *curItemId, double curPosSec) {
  if (!sb_signed_in() || !sb_auth_key()) return;
  if (curItemId && *curItemId) {
    copy_s(SP.pendingQueueItemId, sizeof SP.pendingQueueItemId, curItemId);
    SP.pendingQueuePos = curPosSec > 0 ? curPosSec : 0;
  } else {
    SP.pendingQueueItemId[0] = 0;
    SP.pendingQueuePos = 0;
  }

  char fallback[128];
  if (!groupName || !*groupName) {
    const char *un = sb_user_email();
    snprintf(fallback, sizeof fallback, "%s%sSyncPlay",
             (un && *un) ? un : "LG TV",
             (un && *un) ? "'s " : " ");
    groupName = fallback;
  }
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "GroupName", groupName);
  post_sp_cjson("/SyncPlay/New", j, on_simple_sp_cb, (void *)"New");
}

void syncplay_join(const char *groupId) {
  if (!groupId || !*groupId) return;
  SP.pendingQueueItemId[0] = 0;
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "GroupId", groupId);
  post_sp_cjson("/SyncPlay/Join", j, on_simple_sp_cb, (void *)"Join");
}

void syncplay_leave(void) {
  post_sp_json("/SyncPlay/Leave", "{}", NULL, NULL);
  clear_group();
  toast(T("Left SyncPlay group"), 2200, "SyncPlay");
  syncplay_refresh_groups();
}

void syncplay_set_queue(const char *itemId, double posSec) {
  if (!SP.inGroup || !itemId || !*itemId) return;
  cJSON *j = cJSON_CreateObject();
  cJSON *q = cJSON_CreateArray();
  cJSON_AddItemToArray(q, cJSON_CreateString(itemId));
  cJSON_AddItemToObject(j, "PlayingQueue", q);
  cJSON_AddNumberToObject(j, "PlayingItemPosition", 0);
  double ticks = posSec > 0 ? posSec * SP_TICKS_PER_SEC : 0;
  cJSON_AddNumberToObject(j, "StartPositionTicks", ticks);
  copy_s(SP.currentItemId, sizeof SP.currentItemId, itemId);
  fprintf(stderr, "[syncplay] SetNewQueue item=%s pos=%.1f s\n", itemId, posSec > 0 ? posSec : 0);
  post_sp_cjson("/SyncPlay/SetNewQueue", j, on_simple_sp_cb, (void *)"SetNewQueue");
}

void syncplay_send_pause(void) {
  if (!SP.inGroup || SP.applyingRemote) return;
  post_sp_json("/SyncPlay/Pause", "{}", NULL, NULL);
}

void syncplay_send_unpause(void) {
  if (!SP.inGroup || SP.applyingRemote) return;
  post_sp_json("/SyncPlay/Unpause", "{}", NULL, NULL);
}

void syncplay_send_seek(double posSec) {
  if (!SP.inGroup || SP.applyingRemote) return;
  cJSON *j = cJSON_CreateObject();
  double ticks = posSec > 0 ? posSec * SP_TICKS_PER_SEC : 0;
  cJSON_AddNumberToObject(j, "PositionTicks", ticks);
  post_sp_cjson("/SyncPlay/Seek", j, NULL, NULL);
}

static void send_buffer_state(const char *endpoint, const char *itemId, double posSec, int isPlaying) {
  if (!SP.inGroup || !SP.playlistItemId[0] || !itemId || !*itemId) return;
  if (SP.currentItemId[0] && strcmp(itemId, SP.currentItemId)) return;
  char when[40];
  format_utc_iso(when, sizeof when);
  cJSON *j = cJSON_CreateObject();
  cJSON_AddStringToObject(j, "When", when);
  cJSON_AddNumberToObject(j, "PositionTicks", posSec > 0 ? posSec * SP_TICKS_PER_SEC : 0);
  cJSON_AddBoolToObject(j, "IsPlaying", isPlaying ? 1 : 0);
  cJSON_AddStringToObject(j, "PlaylistItemId", SP.playlistItemId);
  post_sp_cjson(endpoint, j, NULL, NULL);
}

void syncplay_notify_ready(const char *itemId, double posSec, int isPlaying) {
  send_buffer_state("/SyncPlay/Ready", itemId, posSec, isPlaying);
}

void syncplay_notify_buffering(const char *itemId, double posSec, int isPlaying) {
  send_buffer_state("/SyncPlay/Buffering", itemId, posSec, isPlaying);
}

/* ---- WebSocket dispatch ----------------------------------------------------------------- */
static void handle_group_update(const cJSON *data) {
  if (!data) return;
  const char *gid = js_str(data, "GroupId", "");
  const char *type = js_str(data, "Type", "");
  const cJSON *inner = cJSON_GetObjectItemCaseSensitive(data, "Data");

  if (!strcasecmp(type, "GroupJoined")) {
    SpGroup g;
    fill_group_from_dto(&g, inner ? inner : data);
    if (!g.groupId[0] && gid[0]) copy_s(g.groupId, sizeof g.groupId, gid);
    SP.inGroup = 1;
    copy_s(SP.groupId, sizeof SP.groupId, g.groupId);
    copy_s(SP.groupName, sizeof SP.groupName, g.groupName);
    copy_s(SP.state, sizeof SP.state, g.state);
    SP.nParticipants = g.nParticipants;
    for (int i = 0; i < g.nParticipants; i++) copy_s(SP.participants[i], 64, g.participants[i]);
    SP.lastPingSentAt = 0;
    bump_ver();

    char msg[192];
    snprintf(msg, sizeof msg, "%s: %s", T("Joined SyncPlay"), SP.groupName[0] ? SP.groupName : "Group");
    toast(msg, 2600, "SyncPlay");
    fprintf(stderr, "[syncplay] GroupJoined id=%s name=%s (%d participants)\n",
            SP.groupId, SP.groupName, SP.nParticipants);

    if (SP.pendingQueueItemId[0]) {
      char qid[SB_ID];
      copy_s(qid, sizeof qid, SP.pendingQueueItemId);
      double qpos = SP.pendingQueuePos;
      SP.pendingQueueItemId[0] = 0;
      SP.pendingQueuePos = 0;
      syncplay_set_queue(qid, qpos);
    } else {
      char curVid[SB_ID] = "";
      player_current_vid(curVid, sizeof curVid);
      /* Notice: PlayQueue usually follows GroupJoined right away; avoid overriding an existing group's queue */
      (void)curVid;
    }
    syncplay_refresh_groups();
  } else if (!strcasecmp(type, "GroupLeft") || !strcasecmp(type, "NotInGroup") || !strcasecmp(type, "GroupDoesNotExist")) {
    if (SP.inGroup) {
      clear_group();
      toast(T("Left SyncPlay group"), 2400, "SyncPlay");
      syncplay_refresh_groups();
    }
  } else if (!strcasecmp(type, "UserJoined") || !strcasecmp(type, "UserLeft")) {
    int joined = !strcasecmp(type, "UserJoined");
    const char *uname = "";
    if (cJSON_IsString(inner) && inner->valuestring) uname = inner->valuestring;
    else if (inner) uname = js_str(inner, "UserName", js_str(inner, "Name", ""));
    if (uname && *uname) {
      char msg[160];
      snprintf(msg, sizeof msg, "%s %s", uname, joined ? T("joined SyncPlay") : T("left SyncPlay"));
      toast(msg, 2200, "SyncPlay");
    }
    syncplay_refresh_groups();
  } else if (!strcasecmp(type, "StateUpdate")) {
    if (!SP.inGroup || (gid[0] && SP.groupId[0] && strcmp(gid, SP.groupId))) return;
    const char *st = inner ? js_str(inner, "State", "") : "";
    if (*st) {
      copy_s(SP.state, sizeof SP.state, st);
      bump_ver();
    }
  } else if (!strcasecmp(type, "PlayQueue")) {
    if (!SP.inGroup || (gid[0] && SP.groupId[0] && strcmp(gid, SP.groupId))) return;
    if (!inner) return;
    const cJSON *pl = js_arr(inner, "Playlist");
    int npl = pl ? cJSON_GetArraySize(pl) : 0;
    if (npl <= 0) {
      SP.currentItemId[0] = 0;
      SP.playlistItemId[0] = 0;
      bump_ver();
      return;
    }
    int idx = (int)js_num(inner, "PlayingItemIndex", js_num(inner, "PlayingItemPosition", 0));
    if (idx < 0 || idx >= npl) idx = 0;
    const cJSON *item = cJSON_GetArrayItem(pl, idx);
    const char *itemId = js_str(item, "ItemId", "");
    const char *plItemId = js_str(item, "PlaylistItemId", "");
    double startTicks = js_num(inner, "StartPositionTicks", 0);
    double startSec = startTicks > 0 ? startTicks / SP_TICKS_PER_SEC : 0;
    int isPlaying = js_bool(inner, "IsPlaying", 0);
    if (!*itemId) return;

    copy_s(SP.currentItemId, sizeof SP.currentItemId, itemId);
    copy_s(SP.playlistItemId, sizeof SP.playlistItemId, plItemId);
    bump_ver();

    char curVid[SB_ID] = "";
    player_current_vid(curVid, sizeof curVid);
    if (curVid[0] && !strcmp(curVid, itemId)) {
      syncplay_notify_ready(itemId, startSec, isPlaying);
    } else {
      const char *srv = jf_server_url();
      const char *uid = sb_user_id();
      if (!srv[0] || !uid[0] || !sb_auth_key()) return;
      SP.itemFetchTok++;
      ItemFetchCtx *ctx = calloc(1, sizeof *ctx);
      if (!ctx) return;
      ctx->tok = SP.itemFetchTok;
      copy_s(ctx->itemId, sizeof ctx->itemId, itemId);
      ctx->startSec = startSec;
      char url[600], hdr[512];
      snprintf(url, sizeof url, "%s/Users/%s/Items/%s", srv, uid, itemId);
      jf_auth_header(hdr, sizeof hdr);
      net_get_hdr(url, hdr, on_item_info, ctx);
    }
  }
}

static void exec_cmd(int cmd, double posSec) {
  SP.applyingRemote = 1;
  player_syncplay_apply(cmd, posSec);
  SP.applyingRemote = 0;
}

static void handle_command(const cJSON *data) {
  if (!data || !SP.inGroup) return;
  const char *gid = js_str(data, "GroupId", "");
  if (gid[0] && SP.groupId[0] && strcmp(gid, SP.groupId)) return;

  const char *cs = js_str(data, "Command", "");
  int cmd = 0;
  if (!strcasecmp(cs, "Pause")) cmd = 1;
  else if (!strcasecmp(cs, "Unpause")) cmd = 2;
  else if (!strcasecmp(cs, "Seek")) cmd = 3;
  else if (!strcasecmp(cs, "Stop")) cmd = 4;
  if (!cmd) return;

  double ticks = js_num(data, "PositionTicks", -1);
  double posSec = ticks >= 0 ? ticks / SP_TICKS_PER_SEC : -1;

  double whenSec = parse_utc_iso(js_str(data, "When", ""));
  double emitSec = parse_utc_iso(js_str(data, "EmittedAt", ""));
  double delay = (whenSec > 0 && emitSec > 0) ? (whenSec - emitSec) : 0;
  if (delay < 0) delay = 0;
  if (delay > 10.0) delay = 10.0;

  fprintf(stderr, "[syncplay] cmd=%s pos=%.2f s delay=%.3f s\n", cs, posSec, delay);
  if (delay <= 0.02) {
    SP.hasPendingCmd = 0;
    exec_cmd(cmd, posSec);
  } else {
    SP.hasPendingCmd = 1;
    SP.pendingCmd = cmd;
    SP.pendingPosSec = posSec;
    SP.pendingExecAt = app_now() + delay;
  }
}

void syncplay_on_ws(const char *msgType, const void *cjsonData) {
  if (!msgType || !*msgType) return;
  const cJSON *data = (const cJSON *)cjsonData;
  if (!strcasecmp(msgType, "SyncPlayGroupUpdate")) handle_group_update(data);
  else if (!strcasecmp(msgType, "SyncPlayCommand")) handle_command(data);
}

void syncplay_tick(void) {
  if (!sb_signed_in()) {
    if (SP.inGroup) clear_group();
    return;
  }

  double now = app_now();
  if (SP.hasPendingCmd && now >= SP.pendingExecAt) {
    SP.hasPendingCmd = 0;
    exec_cmd(SP.pendingCmd, SP.pendingPosSec);
  }

  if (SP.inGroup && !SP.pingInFlight && now - SP.lastPingSentAt >= 15.0) {
    SP.lastPingSentAt = now;
    SP.pingReqStart = now;
    SP.pingInFlight = 1;
    cJSON *j = cJSON_CreateObject();
    cJSON_AddNumberToObject(j, "Ping", SP.measuredPingMs);
    post_sp_cjson("/SyncPlay/Ping", j, on_ping_done, NULL);
  }
}
