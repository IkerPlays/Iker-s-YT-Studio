#include "yt.h"
#include "net.h"
#include "cJSON.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

/* Same files Iker's Tube writes, so signing in once in Tube is enough. */
#define CLIENT_PATH "sdmc:/3ds/IkersTube/studio_client.txt" /* line 1: client id, line 2: secret */
#define TOKENS_PATH "sdmc:/3ds/IkersTube/studio_tokens.txt" /* line 1: refresh token */
#define API         "https://www.googleapis.com/youtube/v3/"
#define TOKEN_URL   "https://oauth2.googleapis.com/token"
#define LOG_DIR     "sdmc:/3ds/IkersYTStudio"
#define LOG_PATH    "sdmc:/3ds/IkersYTStudio/log.txt"

static char client_id[256], client_secret[256], refresh_token[512], access_token[2048];
static char last_error[200];
static int ready;

/* Keeps the last problem for the screen and adds it to log.txt on the SD card. */
static void set_error(const char *msg)
{
    snprintf(last_error, sizeof last_error, "%s", msg);
    /* The chat asks again every few seconds: write the same problem only once in a row. */
    static char logged[200];
    if (strcmp(logged, msg) == 0)
        return;
    snprintf(logged, sizeof logged, "%s", msg);
    FILE *f = fopen(LOG_PATH, "a");
    if (f) {
        /* Keep the card from filling up: past 256 KB the log starts again. */
        fseek(f, 0, SEEK_END); /* append mode does not always start at the end */
        if (ftell(f) > 256 * 1024) {
            fclose(f);
            f = fopen(LOG_PATH, "w");
            if (!f)
                return;
        }
        fprintf(f, "%s\n", msg);
        fclose(f);
    }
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
    if (cJSON_IsString(err) && strcmp(err->valuestring, "invalid_grant") == 0)
        /* Google ends the login after some days in "testing" mode, or when it is revoked. */
        set_error("La sesión de Studio caducó. Vuelve a iniciarla en Iker's Tube (pestaña Studio).");
    else if (cJSON_IsString(desc))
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
    mkdir(LOG_DIR, 0777);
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

static char uploads_id[64], next_page[256];

/* Asks for one page of uploads and appends it to the list (after the ones already there). */
static int fetch_video_page(YtVideo *list, int *count)
{
    int first = *count;
    char url[600];
    if (next_page[0])
        snprintf(url, sizeof url, API "playlistItems?part=snippet&maxResults=%d&playlistId=%s&pageToken=%s",
                 YT_VIDEO_PAGE, uploads_id, next_page);
    else
        snprintf(url, sizeof url, API "playlistItems?part=snippet&maxResults=%d&playlistId=%s", YT_VIDEO_PAGE, uploads_id);

    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    next_page[0] = '\0';
    cJSON *root = cJSON_Parse(resp);
    cJSON *token = root ? cJSON_GetObjectItemCaseSensitive(root, "nextPageToken") : NULL;
    if (cJSON_IsString(token))
        snprintf(next_page, sizeof next_page, "%s", token->valuestring);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    int n = cJSON_GetArraySize(items);

    char ids[YT_VIDEO_PAGE * 13 + 1] = "";
    for (int i = 0; i < n && *count < YT_VIDEO_MAX; i++) {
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
        copy_field(snippet, "publishedAt", v->published, sizeof v->published);
        v->published[10] = '\0'; /* keep only the date part */
        snprintf(v->privacy, sizeof v->privacy, "-");
        snprintf(v->views, sizeof v->views, "-");
        if (ids[0])
            strncat(ids, ",", sizeof ids - strlen(ids) - 1);
        strncat(ids, v->id, sizeof ids - strlen(ids) - 1);
        (*count)++;
    }
    cJSON_Delete(root);
    free(resp);

    if (*count == first)
        return 0;

    /* Privacy and views of the new ones. */
    char url2[600];
    snprintf(url2, sizeof url2, API "videos?part=status,statistics&id=%s", ids);
    resp = api("GET", url2, NULL, NULL, &status);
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
        for (int j = first; j < *count; j++) {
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

int yt_videos(YtVideo *list, int *count)
{
    *count = 0;
    next_page[0] = '\0';
    if (!uploads_playlist(uploads_id, sizeof uploads_id))
        return -1;
    return fetch_video_page(list, count);
}

int yt_videos_more(YtVideo *list, int *count)
{
    if (*count >= YT_VIDEO_MAX)
        next_page[0] = '\0'; /* the list is full: nothing more to show */
    if (!next_page[0] || uploads_id[0] == '\0')
        return 0;
    return fetch_video_page(list, count);
}

int yt_has_more_videos(void)
{
    return next_page[0] != '\0';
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

/* ---- live broadcasts ---- */

/* Titles go into JSON by hand: drop the characters that would break it. */
static void json_safe(const char *in, char *out, size_t size)
{
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < size; i++) {
        unsigned char c = (unsigned char)in[i];
        if (c == '"' || c == '\\' || c < 0x20)
            c = ' ';
        out[j++] = (char)c;
    }
    out[j] = '\0';
}

int yt_broadcasts(YtBroadcast *list, int *count)
{
    *count = 0;
    long status = 0;
    char *resp = api("GET",
                     API "liveBroadcasts?part=snippet,status,contentDetails,liveStreamingDetails&broadcastStatus=all&mine=true&maxResults=10",
                     NULL, NULL, &status);
    if (!resp)
        return -1;

    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    int n = cJSON_GetArraySize(items);
    if (n > YT_LIVE_MAX)
        n = YT_LIVE_MAX;
    for (int i = 0; i < n; i++) {
        cJSON *item = cJSON_GetArrayItem(items, i);
        YtBroadcast *b = &list[*count];
        memset(b, 0, sizeof *b);
        copy_field(item, "id", b->id, sizeof b->id);
        cJSON *snippet = cJSON_GetObjectItemCaseSensitive(item, "snippet");
        cJSON *st = cJSON_GetObjectItemCaseSensitive(item, "status");
        cJSON *details = cJSON_GetObjectItemCaseSensitive(item, "contentDetails");
        copy_field(snippet, "title", b->title, sizeof b->title);
        copy_field(st, "lifeCycleStatus", b->lifeCycle, sizeof b->lifeCycle);
        copy_field(st, "privacyStatus", b->privacy, sizeof b->privacy);
        copy_field(details, "boundStreamId", b->streamId, sizeof b->streamId);
        cJSON *live = cJSON_GetObjectItemCaseSensitive(item, "liveStreamingDetails");
        copy_field(live, "actualStartTime", b->started, sizeof b->started);
        (*count)++;
    }
    cJSON_Delete(root);
    free(resp);
    return 0;
}

static int bind_stream(const char *broadcast_id, const char *stream_id)
{
    char url[256];
    snprintf(url, sizeof url, API "liveBroadcasts/bind?id=%s&streamId=%s&part=id", broadcast_id, stream_id);
    long status = 0;
    char *resp = api("POST", url, "", NULL, &status);
    int ok = resp != NULL;
    free(resp);
    return ok ? 0 : -1;
}

int yt_broadcast_create(const char *title, const char *privacy, YtBroadcast *out)
{
    char safe[96];
    json_safe(title, safe, sizeof safe);
    memset(out, 0, sizeof *out);

    /* 1. The stream (where OBS sends the video). */
    char body[512];
    snprintf(body, sizeof body,
             "{\"snippet\": {\"title\": \"%s\"}, \"cdn\": {\"ingestionType\": \"rtmp\", "
             "\"resolution\": \"variable\", \"frameRate\": \"variable\"}}",
             safe);
    long status = 0;
    char *resp = api("POST", API "liveStreams?part=snippet,cdn", body, "application/json; charset=UTF-8", &status);
    if (!resp)
        return -1;
    cJSON *root = cJSON_Parse(resp);
    copy_field(root, "id", out->streamId, sizeof out->streamId);
    cJSON_Delete(root);
    free(resp);
    if (out->streamId[0] == '\0' || strcmp(out->streamId, "-") == 0) {
        set_error("YouTube no creó el stream.");
        return -1;
    }

    /* 2. The broadcast (the page people watch). */
    snprintf(body, sizeof body,
             "{\"snippet\": {\"title\": \"%s\"}, \"status\": {\"privacyStatus\": \"%s\", \"selfDeclaredMadeForKids\": false}, "
             "\"contentDetails\": {\"enableAutoStart\": false, \"enableAutoStop\": false}}",
             safe, privacy);
    resp = api("POST", API "liveBroadcasts?part=snippet,status,contentDetails", body,
               "application/json; charset=UTF-8", &status);
    if (!resp)
        return -1;
    root = cJSON_Parse(resp);
    copy_field(root, "id", out->id, sizeof out->id);
    cJSON_Delete(root);
    free(resp);
    if (out->id[0] == '\0' || strcmp(out->id, "-") == 0) {
        set_error("YouTube no creó el directo. ¿Tiene el canal los directos activados?");
        return -1;
    }

    /* 3. Link them. */
    if (bind_stream(out->id, out->streamId) != 0) {
        set_error("No se pudo unir el directo con su stream.");
        return -1;
    }
    snprintf(out->title, sizeof out->title, "%s", safe);
    snprintf(out->lifeCycle, sizeof out->lifeCycle, "created");
    snprintf(out->privacy, sizeof out->privacy, "%s", privacy);
    return 0;
}

int yt_stream_key(const char *stream_id, char *server, size_t server_size, char *key, size_t key_size)
{
    char url[256];
    snprintf(url, sizeof url, API "liveStreams?part=cdn&id=%s", stream_id);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    int ok = 0;
    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    if (item) {
        cJSON *cdn = cJSON_GetObjectItemCaseSensitive(item, "cdn");
        cJSON *info = cJSON_GetObjectItemCaseSensitive(cdn, "ingestionInfo");
        copy_field(info, "ingestionAddress", server, server_size);
        copy_field(info, "streamName", key, key_size);
        ok = key[0] && strcmp(key, "-") != 0;
    }
    cJSON_Delete(root);
    free(resp);
    return ok ? 0 : -1;
}

static int transition(const char *id, const char *to)
{
    char url[256];
    snprintf(url, sizeof url, API "liveBroadcasts/transition?broadcastStatus=%s&id=%s&part=id", to, id);
    long status = 0;
    char *resp = api("POST", url, "", NULL, &status);
    int ok = resp != NULL;
    free(resp);
    return ok ? 0 : -1;
}

int yt_broadcast_go_live(const char *id)
{
    /* "testing" is needed first on some channels; if it is already testing, that error is ignored. */
    transition(id, "testing");
    return transition(id, "live");
}

int yt_broadcast_end(const char *id)
{
    return transition(id, "complete");
}

static int set_string(cJSON *obj, const char *key, const char *value)
{
    cJSON *s = cJSON_CreateString(value);
    if (!s)
        return 0;
    cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
    cJSON_AddItemToObject(obj, key, s);
    return 1;
}

int yt_set_title(const char *video_id, const char *title)
{
    char url[256];
    snprintf(url, sizeof url, API "videos?part=snippet&id=%s", video_id);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    /* The update replaces the whole snippet, so the current one is copied and only the title changes. */
    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    cJSON *current = item ? cJSON_GetObjectItemCaseSensitive(item, "snippet") : NULL;
    if (!current) {
        cJSON_Delete(root);
        free(resp);
        set_error("No encuentro ese vídeo.");
        return -1;
    }

    cJSON *snippet = cJSON_Duplicate(current, 1);
    cJSON_Delete(root);
    free(resp);
    if (!snippet) {
        set_error("Sin memoria.");
        return -1;
    }
    set_string(snippet, "title", title);

    cJSON *update = cJSON_CreateObject();
    set_string(update, "id", video_id);
    cJSON_AddItemToObject(update, "snippet", snippet);
    char *body = cJSON_PrintUnformatted(update);
    cJSON_Delete(update);
    if (!body) {
        set_error("Sin memoria.");
        return -1;
    }

    resp = api("PUT", API "videos?part=snippet", body, "application/json; charset=UTF-8", &status);
    free(body);
    int ok = resp != NULL;
    free(resp);
    return ok ? 0 : -1;
}

/* ---- live chat ---- */

int yt_live_chat_id(const char *broadcast_id, char *out, size_t size)
{
    char url[256];
    snprintf(url, sizeof url, API "liveBroadcasts?part=snippet&id=%s", broadcast_id);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    int ok = 0;
    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    cJSON *snippet = item ? cJSON_GetObjectItemCaseSensitive(item, "snippet") : NULL;
    cJSON *chat = snippet ? cJSON_GetObjectItemCaseSensitive(snippet, "liveChatId") : NULL;
    if (cJSON_IsString(chat) && chat->valuestring[0]) {
        snprintf(out, size, "%s", chat->valuestring);
        ok = 1;
    }
    cJSON_Delete(root);
    free(resp);
    if (!ok)
        set_error("Este directo no tiene chat todavía.");
    return ok ? 0 : -1;
}

static void keep_message(YtChatMsg *msgs, int *count, const char *author, const char *text)
{
    if (*count == YT_CHAT_KEEP) {
        memmove(&msgs[0], &msgs[1], sizeof(YtChatMsg) * (YT_CHAT_KEEP - 1));
        *count = YT_CHAT_KEEP - 1;
    }
    snprintf(msgs[*count].author, sizeof msgs[*count].author, "%s", author);
    snprintf(msgs[*count].text, sizeof msgs[*count].text, "%s", text);
    (*count)++;
}

int yt_chat_poll(const char *chat_id, char *token, size_t token_size, int *poll_ms,
                 YtChatMsg *msgs, int *count)
{
    char url[600];
    if (token[0])
        snprintf(url, sizeof url, API "liveChat/messages?part=snippet,authorDetails&maxResults=50&liveChatId=%s&pageToken=%s",
                 chat_id, token);
    else
        snprintf(url, sizeof url, API "liveChat/messages?part=snippet,authorDetails&maxResults=50&liveChatId=%s", chat_id);

    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    cJSON *root = cJSON_Parse(resp);
    if (root) {
        cJSON *next = cJSON_GetObjectItemCaseSensitive(root, "nextPageToken");
        if (cJSON_IsString(next))
            snprintf(token, token_size, "%s", next->valuestring);
        cJSON *wait = cJSON_GetObjectItemCaseSensitive(root, "pollingIntervalMillis");
        if (cJSON_IsNumber(wait) && wait->valueint >= 1000)
            *poll_ms = wait->valueint;

        cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");
        int n = cJSON_GetArraySize(items);
        for (int i = 0; i < n; i++) {
            cJSON *item = cJSON_GetArrayItem(items, i);
            cJSON *snippet = cJSON_GetObjectItemCaseSensitive(item, "snippet");
            cJSON *author = cJSON_GetObjectItemCaseSensitive(item, "authorDetails");
            cJSON *type = cJSON_GetObjectItemCaseSensitive(snippet, "type");
            cJSON *shown = cJSON_GetObjectItemCaseSensitive(snippet, "displayMessage");
            cJSON *name = cJSON_GetObjectItemCaseSensitive(author, "displayName");
            if (!cJSON_IsString(type) || strcmp(type->valuestring, "textMessageEvent") != 0)
                continue;
            if (!cJSON_IsString(shown))
                continue;
            keep_message(msgs, count, cJSON_IsString(name) ? name->valuestring : "?", shown->valuestring);
        }
    }
    cJSON_Delete(root);
    free(resp);
    return 0;
}

int yt_chat_send(const char *chat_id, const char *text)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *snippet = cJSON_CreateObject();
    cJSON *details = cJSON_CreateObject();
    cJSON_AddItemToObject(details, "messageText", cJSON_CreateString(text));
    cJSON_AddItemToObject(snippet, "liveChatId", cJSON_CreateString(chat_id));
    cJSON_AddItemToObject(snippet, "type", cJSON_CreateString("textMessageEvent"));
    cJSON_AddItemToObject(snippet, "textMessageDetails", details);
    cJSON_AddItemToObject(root, "snippet", snippet);
    char *body = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!body) {
        set_error("Sin memoria.");
        return -1;
    }

    long status = 0;
    char *resp = api("POST", API "liveChat/messages?part=snippet", body, "application/json; charset=UTF-8", &status);
    free(body);
    int ok = resp != NULL;
    free(resp);
    return ok ? 0 : -1;
}

int yt_fill_viewers(YtBroadcast *b)
{
    char url[256];
    snprintf(url, sizeof url, API "videos?part=liveStreamingDetails&id=%s", b->id);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    cJSON *item = cJSON_GetArraySize(items) > 0 ? cJSON_GetArrayItem(items, 0) : NULL;
    cJSON *details = item ? cJSON_GetObjectItemCaseSensitive(item, "liveStreamingDetails") : NULL;
    copy_field(details, "concurrentViewers", b->viewers, sizeof b->viewers);
    cJSON_Delete(root);
    free(resp);
    return 0;
}

/* YouTube sends comments as HTML: <br> becomes a space, other tags go, and the usual entities are decoded. */
static void plain_text(const char *in, char *out, size_t size)
{
    static const struct { const char *name; char ch; } entities[] = {
        {"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&#39;", '\''}, {"&apos;", '\''}, {"&nbsp;", ' '},
    };
    size_t j = 0;
    int in_tag = 0;
    for (size_t i = 0; in[i] && j + 1 < size; i++) {
        if (in[i] == '<') {
            if (strncasecmp(in + i, "<br", 3) == 0 && j + 1 < size)
                out[j++] = ' ';
            in_tag = 1;
            continue;
        }
        if (in[i] == '>') {
            in_tag = 0;
            continue;
        }
        if (in_tag)
            continue;
        if (in[i] == '&') {
            int decoded = 0;
            for (size_t e = 0; e < sizeof entities / sizeof entities[0]; e++) {
                size_t n = strlen(entities[e].name);
                if (strncmp(in + i, entities[e].name, n) == 0) {
                    out[j++] = entities[e].ch;
                    i += n - 1;
                    decoded = 1;
                    break;
                }
            }
            if (decoded)
                continue;
        }
        out[j++] = in[i];
    }
    out[j] = '\0';
}

int yt_comments(const char *video_id, YtComment *list, int *count)
{
    *count = 0;
    char url[256];
    snprintf(url, sizeof url, API "commentThreads?part=snippet&maxResults=%d&order=time&videoId=%s",
             YT_COMMENT_MAX, video_id);
    long status = 0;
    char *resp = api("GET", url, NULL, NULL, &status);
    if (!resp)
        return -1;

    cJSON *root = cJSON_Parse(resp);
    cJSON *items = root ? cJSON_GetObjectItemCaseSensitive(root, "items") : NULL;
    int n = cJSON_GetArraySize(items);
    if (n > YT_COMMENT_MAX)
        n = YT_COMMENT_MAX;
    for (int i = 0; i < n; i++) {
        cJSON *thread = cJSON_GetArrayItem(items, i);
        cJSON *snippet = cJSON_GetObjectItemCaseSensitive(thread, "snippet");
        cJSON *top = snippet ? cJSON_GetObjectItemCaseSensitive(snippet, "topLevelComment") : NULL;
        cJSON *c = top ? cJSON_GetObjectItemCaseSensitive(top, "snippet") : NULL;
        if (!c)
            continue;
        YtComment *k = &list[*count];
        memset(k, 0, sizeof *k);
        copy_field(c, "authorDisplayName", k->author, sizeof k->author);
        cJSON *text = cJSON_GetObjectItemCaseSensitive(c, "textDisplay");
        if (cJSON_IsString(text))
            plain_text(text->valuestring, k->text, sizeof k->text);
        copy_field(c, "likeCount", k->likes, sizeof k->likes);
        (*count)++;
    }
    cJSON_Delete(root);
    free(resp);
    return 0;
}
