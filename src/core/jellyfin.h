/* Jellyfin REST API helpers for authentication, Quick Connect, and playback reporting. */
#ifndef SB_JELLYFIN_H
#define SB_JELLYFIN_H
#include <stddef.h>
#include "core/stremio.h"

const char *jf_server_url(void);
void jf_normalize_server(const char *in, char *out, size_t cap);
void jf_auth_header(char *out, size_t cap);
void jf_login(const char *server, const char *username, const char *password, SbCb cb, void *ud);

typedef void (*JfQcInitCb)(int ok, const char *code, const char *secret, const char *err, void *ud);
unsigned jf_qc_initiate(const char *server, JfQcInitCb cb, void *ud);

typedef void (*JfQcPollCb)(int ok, int authenticated, void *ud);
unsigned jf_qc_poll(const char *server, const char *secret, JfQcPollCb cb, void *ud);

void jf_qc_authenticate(const char *server, const char *secret, SbCb cb, void *ud);

void jf_report_play_start(const char *vid, const char *streamUrl);
void jf_report_play_paused(int paused);
void jf_report_play_stopped(const char *vid, double posMs);
void jf_report_play_stopped_sync(void);
void jf_reset_progress(const char *id, const char *vid);

void jf_account_save(const char *profId, const char *server, const char *token, const char *uid, const char *uname);
void jf_account_delete(const char *profId);
void jf_account_apply_active(void);
void jf_login_for_add(const char *server, const char *username, const char *password, SbCb cb, void *ud);
void jf_qc_auth_for_add(const char *server, const char *secret, SbCb cb, void *ud);
int jf_user_avatar_url(const char *profId, char *out, size_t cap);

typedef struct {
  int idx;
  char lang[24];
  char name[96];
  char codec[32];
  int channels;
  int isDefault;
} JfAudioTrack;
int jf_stream_audio_tracks(const char *streamUrl, JfAudioTrack *out, int max, int *curIdx);
int jf_hls_switch_audio(const char *hlsUrl, int audioStreamIndex, char *outUrl, size_t cap);

typedef struct {
  char playMethod[32];
  char container[24];
  char vcodec[32];
  double bitrate;
} JfPlayInfo;
int jf_stream_play_info(const char *streamUrl, JfPlayInfo *out);

const char *jf_device_id(void);
void jf_ws_pump(void);
void jf_ws_stop(void);

typedef struct {
  char id[128];
  char name[160];
  char lang[16];
  char format[16];
  char provider[48];
  int downloads;
  int hashMatch;
  int forced;
  int hi;
} JfRemSub;
typedef void (*JfRemSubCb)(JfRemSub *list, int n, int ok, void *ud);
typedef void (*JfRemSubDlCb)(int ok, const char *subUrl, const char *lang, const char *label, void *ud);
void jf_remote_subs_search(const char *itemId, const char *lang3, JfRemSubCb cb, void *ud);
void jf_remote_sub_download(const char *itemId, const char *subId, const char *lang3, const char *format, JfRemSubDlCb cb, void *ud);

#endif
