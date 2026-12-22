#pragma once
#include <3ds.h>

#define YT_VIDEO_MAX 25

typedef struct {
    char title[96];
    char subscribers[24];
    char views[24];
    char videos[24];
} YtChannel;

typedef struct {
    char id[32];
    char title[128];
    char privacy[16]; /* "public", "unlisted" or "private" */
    char views[24];
} YtVideo;

/* Reads the Studio login that Iker's Tube keeps on the SD card and gets an access token.
 * Returns 1 when the account is ready to use. */
int yt_init(void);
int yt_signed_in(void);
/* The last problem in plain words, for the screen. */
const char *yt_error(void);

int yt_channel(YtChannel *out);
/* Fills up to YT_VIDEO_MAX latest uploads. Returns 0 on success. */
int yt_videos(YtVideo *list, int *count);
int yt_set_privacy(const char *video_id, const char *privacy);

/* ---- live broadcasts (YouTube Live API) ---- */
#define YT_LIVE_MAX 10

typedef struct {
    char id[32];       /* broadcast id */
    char streamId[32]; /* the stream OBS sends to */
    char title[96];
    char lifeCycle[24]; /* created, ready, testing, live, complete, ... */
    char privacy[16];
} YtBroadcast;

int yt_broadcasts(YtBroadcast *list, int *count);
/* Creates the stream and the broadcast and links them. */
int yt_broadcast_create(const char *title, const char *privacy, YtBroadcast *out);
/* The address and key to put in OBS for this stream. */
int yt_stream_key(const char *stream_id, char *server, size_t server_size, char *key, size_t key_size);
int yt_broadcast_go_live(const char *id);
int yt_broadcast_end(const char *id);

/* Changes the title of one of your videos. Keeps the rest of its snippet (description, tags, category). */
int yt_set_title(const char *video_id, const char *title);
