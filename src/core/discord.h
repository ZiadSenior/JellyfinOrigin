/* Discord Rich Presence (RPC) via Discord Gateway (unofficial user-token RPC). */
#ifndef SB_DISCORD_H
#define SB_DISCORD_H
#include <stddef.h>

#define DISCORD_DEFAULT_APP_ID "1585723720087896188"
#define DISCORD_SMALL_LOGO_URL "https://raw.githubusercontent.com/ZiadSenior/JellyfinOrigin/main/assets/logo.png"

typedef struct {
  int active;
  int isEpisode;
  int isPaused;
  int isLive;
  int year;
  int season;
  int episode;
  double posSec;
  double durSec;
  float speed;
  char mediaId[64];
  char title[256];
  char seriesName[256];
  char epTitle[256];
  char posterUrl[512];
  char imdbId[24];
} DiscordPlayback;

typedef struct {
  int showPaused;
  int showTimestamps;
  int showArtwork;
  int statusDisplayTitle;
  char appId[32];
} DiscordFmtOpts;

/* Pure formatting & URL helpers (unit-testable without SDL/OpenSSL). */
int   discord_is_public_image_url(const char *url);
void  discord_pick_artwork_url(const DiscordPlayback *pb, char *out, size_t cap);
char *discord_build_activity_json(const DiscordPlayback *pb, const DiscordFmtOpts *opt,
                                  long long nowMs, const char *largeAsset, const char *smallAsset);

#ifndef DISCORD_UNIT_TEST
void        discord_init(void);
void        discord_pump(void);
void        discord_shutdown(void);
void        discord_set_playback(const DiscordPlayback *pb);
void        discord_clear_playback(void);
void        discord_send_test(void);
void        discord_sign_out(void);
void        discord_config_changed(void);
int         discord_signed_in(void);
const char *discord_user_name(void);
void        discord_status_text(char *out, size_t cap);
unsigned    discord_version(void);
unsigned    discord_cred_version(void);
#endif

#endif
