/* Jellyfin SyncPlay group management and synchronized playback client. */
#ifndef SB_SYNCPLAY_H
#define SB_SYNCPLAY_H

typedef struct {
  char groupId[64];
  char groupName[128];
  char state[32];
  char participants[16][64];
  int nParticipants;
} SpGroup;

int syncplay_in_group(void);
const char *syncplay_group_id(void);
const char *syncplay_group_name(void);
const char *syncplay_group_state(void);
int syncplay_participants(char (*out)[64], int max);
int syncplay_groups(SpGroup *out, int max);
int syncplay_groups_loading(void);
unsigned syncplay_version(void);
int syncplay_is_remote(void);
int syncplay_matches_queue(const char *itemId);

void syncplay_refresh_groups(void);
void syncplay_create(const char *groupName, const char *curItemId, double curPosSec);
void syncplay_join(const char *groupId);
void syncplay_leave(void);
void syncplay_set_queue(const char *itemId, double posSec);
void syncplay_send_pause(void);
void syncplay_send_unpause(void);
void syncplay_send_seek(double posSec);
void syncplay_notify_ready(const char *itemId, double posSec, int isPlaying);
void syncplay_notify_buffering(const char *itemId, double posSec, int isPlaying);

void syncplay_on_ws(const char *msgType, const void *cjsonData);
void syncplay_tick(void);

#endif
