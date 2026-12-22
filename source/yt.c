#include "yt.h"
#include "net.h"
#include "cJSON.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Same files Iker's Tube writes, so signing in once in Tube is enough. */
#define CLIENT_PATH "sdmc:/3ds/IkersTube/studio_client.txt" /* line 1: client id, line 2: secret */
#define TOKENS_PATH "sdmc:/3ds/IkersTube/studio_tokens.txt" /* line 1: refresh token */
#define API         "https://www.googleapis.com/youtube/v3/"
#define TOKEN_URL   "https://oauth2.googleapis.com/token"

static char client_id[256], client_secret[256], refresh_token[512], access_token[2048];
static char last_error[200];
static int ready;

static void set_error(const char *msg)
{
    snprintf(last_error, sizeof last_error, "%s", msg);
}

const char *yt_error(void)
{
    return last_error;
}

int yt_signed_in(void)
{
    return ready;
}

static int read_line(FILE *f, char *out, size_t size)
{
    if (!fgets(out, (int)size, f))
        return 0;
    out[strcspn(out, "\r\n")] = '\0';
    return out[0] != '\0';
}

static int load_files(void)
{
    FILE *f = fopen(CLIENT_PATH, "r");
    if (!f) {
        set_error("Falta el inicio de sesión de Studio. Hazlo en Iker's Tube (pestaña Studio).");
        return 0;
    }
    int ok = read_line(f, client_id, sizeof client_id) && read_line(f, client_secret, sizeof client_secret);
    fclose(f);
    if (!ok) {
        set_error("studio_client.txt está incompleto.");
        return 0;
    }

    f = fopen(TOKENS_PATH, "r");
    if (!f) {
        set_error("No hay sesión de Studio. Inicia sesión en Iker's Tube (pestaña Studio).");
        return 0;
    }
    ok = read_line(f, refresh_token, sizeof refresh_token);
    fclose(f);
    if (!ok) {
        set_error("studio_tokens.txt está vacío.");
        return 0;
    }
    return 1;
}

/* Google's error text, or "" when the answer has none. */
static void copy_google_error(const char *json)
{
    cJSON *root = cJSON_Parse(json);
    if (!root) {
        set_error("Respuesta de Google no válida.");
        return;
    }
    cJSON *desc = cJSON_GetObjectItemCaseSensitive(root, "error_description");
    cJSON *err = cJSON_GetObjectItemCaseSensitive(root, "error");
    if (cJSON_IsString(desc))
        set_error(desc->valuestring);
    else if (cJSON_IsString(err))
        set_error(err->valuestring);
    else
        set_error("Google rechazó la petición.");
    cJSON_Delete(root);
}

static int refresh_access(void)
{
    char *esc_id = curl_easy_escape(NULL, client_id, 0);
    char *esc_secret = curl_easy_escape(NULL, client_secret, 0);
    char *esc_refresh = curl_easy_escape(NULL, refresh_token, 0);
    if (!esc_id || !esc_secret || !esc_refresh) {
        curl_free(esc_id);
        curl_free(esc_secret);
        curl_free(esc_refresh);
        set_error("Sin memoria para el token.");
        return 0;
    }

    char body[2048];
    snprintf(body, sizeof body,
             "client_id=%s&client_secret=%s&refresh_token=%s&grant_type=refresh_token",
             esc_id, esc_secret, esc_refresh);
    curl_free(esc_id);
    curl_free(esc_secret);
    curl_free(esc_refresh);

    char *resp = NULL;
    long status = 0;
    if (net_request("POST", TOKEN_URL, NULL, body, "application/x-www-form-urlencoded", &resp, &status) != 0) {
        set_error("Sin conexión con Google.");
        return 0;
    }

    int ok = 0;
    if (status == 200) {
        cJSON *root = cJSON_Parse(resp);
        cJSON *tok = root ? cJSON_GetObjectItemCaseSensitive(root, "access_token") : NULL;
        if (cJSON_IsString(tok)) {
            snprintf(access_token, sizeof access_token, "%s", tok->valuestring);
            ok = 1;
        }
        cJSON_Delete(root);
    }
    if (!ok) {
        if (status == 200)
            set_error("Google no devolvió token.");
        else
            copy_google_error(resp);
    }
    free(resp);
    return ok;
}

/* A call to the Data API. A 401 means the access token expired: refresh and retry once.
 * Returns the body (free it) or NULL. */
static char *api(const char *method, const char *url, const char *body, const char *content_type, long *status)
{
    char *resp = NULL;
    if (access_token[0] == '\0' && !refresh_access())
        return NULL;

    if (net_request(method, url, access_token, body, content_type, &resp, status) != 0) {
        set_error("Sin conexión con YouTube.");
        return NULL;
    }
    if (*status == 401) {
        free(resp);
        if (!refresh_access())
            return NULL;
        if (net_request(method, url, access_token, body, content_type, &resp, status) != 0) {
            set_error("Sin conexión con YouTube.");
            return NULL;
        }
    }
    if (*status < 200 || *status >= 300) {
        copy_google_error(resp);
        free(resp);
        return NULL;
    }
    return resp;
}

/* Copies a string field, or "-" when it is missing (YouTube hides some counts). */
static void copy_field(cJSON *obj, const char *key, char *dst, size_t size)
{
    cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    snprintf(dst, size, "%s", cJSON_IsString(item) ? item->valuestring : "-");
}

int yt_init(void)
{
    ready = 0;
    if (!load_files())
        return 0;
    ready = refresh_access();
    return ready;
}

int yt_channel(YtChannel *out)
{
    long status = 0;
    char *resp = api("GET", API "channels?part=snippet,statistics&mine=true", NULL, NULL, &status);
    if (!resp)
        return -1;

    int result = -1;
    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    if (item) {
        cJSON *snippet = cJSON_GetObjectItemCaseSensitive(item, "snippet");
        cJSON *stats = cJSON_GetObjectItemCaseSensitive(item, "statistics");
        copy_field(snippet, "title", out->title, sizeof out->title);
        copy_field(stats, "subscriberCount", out->subscribers, sizeof out->subscribers);
        copy_field(stats, "viewCount", out->views, sizeof out->views);
        copy_field(stats, "videoCount", out->videos, sizeof out->videos);
        result = 0;
    } else {
        set_error("Esta cuenta no tiene canal de YouTube.");
    }
    cJSON_Delete(root);
    free(resp);
    return result;
}

/* The uploads playlist id of the signed-in channel. */
static int uploads_playlist(char *out, size_t size)
{
    long status = 0;
    char *resp = api("GET", API "channels?part=contentDetails&mine=true", NULL, NULL, &status);
    if (!resp)
        return 0;

    int ok = 0;
    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    if (item) {
        cJSON *details = cJSON_GetObjectItemCaseSensitive(item, "contentDetails");
        cJSON *related = cJSON_GetObjectItemCaseSensitive(details, "relatedPlaylists");
        cJSON *uploads = cJSON_GetObjectItemCaseSensitive(related, "uploads");
        if (cJSON_IsString(uploads)) {
            snprintf(out, size, "%s", uploads->valuestring);
            ok = 1;
        }
    }
    if (!ok)
        set_error("No encuentro la lista de subidas del canal.");
    cJSON_Delete(root);
    free(resp);
    return ok;
}

int yt_videos(YtVideo *list, int *count)
{
    *count = 0;

    char uploads[64];
    if (!uploads_playlist(uploads, sizeof uploads))
        return -1;

    /* 1. The latest uploads: id and title. */
    char url[512];
    snprintf(url, sizeof url, API "playlistItems?part=snippet&maxResults=%d&playlistId=%s", YT_VIDEO_MAX, uploads);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    int n = cJSON_GetArraySize(items);
    if (n > YT_VIDEO_MAX)
        n = YT_VIDEO_MAX;

    char ids[YT_VIDEO_MAX * 13 + 1] = "";
    for (int i = 0; i < n; i++) {
        cJSON *item = cJSON_GetArrayItem(items, i);
        cJSON *snippet = cJSON_GetObjectItemCaseSensitive(item, "snippet");
        cJSON *res = cJSON_GetObjectItemCaseSensitive(snippet, "resourceId");
        cJSON *vid = cJSON_GetObjectItemCaseSensitive(res, "videoId");
        if (!cJSON_IsString(vid))
            continue;
        YtVideo *v = &list[*count];
        memset(v, 0, sizeof *v);
        snprintf(v->id, sizeof v->id, "%s", vid->valuestring);
        copy_field(snippet, "title", v->title, sizeof v->title);
        snprintf(v->privacy, sizeof v->privacy, "-");
        snprintf(v->views, sizeof v->views, "-");
        if (ids[0])
            strncat(ids, ",", sizeof ids - strlen(ids) - 1);
        strncat(ids, v->id, sizeof ids - strlen(ids) - 1);
        (*count)++;
    }
    cJSON_Delete(root);
    free(resp);

    if (*count == 0)
        return 0;

    /* 2. Privacy and views of those videos. */
    snprintf(url, sizeof url, API "videos?part=status,statistics&id=%s", ids);
    resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return 0; /* the list is still useful without the extra fields */

    root = cJSON_Parse(resp);
    items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    int m = cJSON_GetArraySize(items);
    for (int i = 0; i < m; i++) {
        cJSON *item = cJSON_GetArrayItem(items, i);
        cJSON *id = cJSON_GetObjectItemCaseSensitive(item, "id");
        if (!cJSON_IsString(id))
            continue;
        for (int j = 0; j < *count; j++) {
            if (strcmp(list[j].id, id->valuestring) != 0)
                continue;
            cJSON *status_obj = cJSON_GetObjectItemCaseSensitive(item, "status");
            cJSON *stats = cJSON_GetObjectItemCaseSensitive(item, "statistics");
            copy_field(status_obj, "privacyStatus", list[j].privacy, sizeof list[j].privacy);
            copy_field(stats, "viewCount", list[j].views, sizeof list[j].views);
            break;
        }
    }
    cJSON_Delete(root);
    free(resp);
    return 0;
}

int yt_set_privacy(const char *video_id, const char *privacy)
{
    char body[256];
    snprintf(body, sizeof body, "{\"id\": \"%s\", \"status\": {\"privacyStatus\": \"%s\"}}", video_id, privacy);

    long status = 0;
    char *resp = api("PUT", API "videos?part=status", body, "application/json; charset=UTF-8", &status);
    int ok = resp != NULL;
    free(resp);
    return ok ? 0 : -1;
}
