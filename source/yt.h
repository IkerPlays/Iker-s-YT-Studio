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
