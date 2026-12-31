#pragma once
#include <3ds.h>

#define YT_VIDEO_MAX 50 /* most videos kept in the list */
#define YT_VIDEO_PAGE 25 /* videos asked for each time */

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
    char published[16]; /* upload date, YYYY-MM-DD */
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
/* Adds the next page of uploads to the list. Does nothing when there are no more. */
int yt_videos_more(YtVideo *list, int *count);
int yt_has_more_videos(void);
int yt_set_privacy(const char *video_id, const char *privacy);

/* ---- live broadcasts (YouTube Live API) ---- */
#define YT_LIVE_MAX 10

typedef struct {
    char id[32];       /* broadcast id */
    char streamId[32]; /* the stream OBS sends to */
    char title[96];
    char lifeCycle[24]; /* created, ready, testing, live, complete, ... */
    char privacy[16];
    char viewers[16];  /* concurrent viewers while live, "-" when unknown */
    char started[24];  /* actual start, ISO 8601 UTC, "-" when not live yet */
} YtBroadcast;

int yt_broadcasts(YtBroadcast *list, int *count);
/* Creates the stream and the broadcast and links them. */
int yt_broadcast_create(const char *title, const char *privacy, YtBroadcast *out);
/* The address and key to put in OBS for this stream. */
int yt_stream_key(const char *stream_id, char *server, size_t server_size, char *key, size_t key_size);
int yt_broadcast_go_live(const char *id);
/* Fills b->viewers with the people watching right now. */
int yt_fill_viewers(YtBroadcast *b);
int yt_broadcast_end(const char *id);

/* Changes the title of one of your videos. Keeps the rest of its snippet (description, tags, category). */
int yt_set_title(const char *video_id, const char *title);

/* ---- live chat ---- */
#define YT_CHAT_KEEP 12

typedef struct {
    char author[48];
    char text[200];
} YtChatMsg;

/* The chat id of a broadcast. Returns 0 when it has one. */
int yt_live_chat_id(const char *broadcast_id, char *out, size_t size);
/* Reads the messages that arrived since `token` (empty the first time) and adds them to `msgs`,
 * keeping the latest YT_CHAT_KEEP. Updates `token` and `poll_ms` (how long to wait before the next call). */
int yt_chat_poll(const char *chat_id, char *token, size_t token_size, int *poll_ms,
                 YtChatMsg *msgs, int *count);
int yt_chat_send(const char *chat_id, const char *text);

/* ---- comments of one of your videos ---- */
#define YT_COMMENT_MAX 10

typedef struct {
    char author[48];
    char text[200];
    char likes[16];
} YtComment;

/* The latest top-level comments of a video. */
int yt_comments(const char *video_id, YtComment *list, int *count);
