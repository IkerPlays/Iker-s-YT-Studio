#include "net.h"

#include <curl/curl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SOC_ALIGN 0x1000
#define SOC_SIZE  0x100000
#define CA_BUNDLE "romfs:/cacert.pem"

static u32 *socBuffer;
static int socReady, sslReady, curlReady;

typedef struct {
    char *data;
    size_t len;
} Buf;

static size_t on_data(char *ptr, size_t size, size_t nmemb, void *userdata)
{
    Buf *b = userdata;
    size_t n = size * nmemb;
    char *p = realloc(b->data, b->len + n + 1);
    if (!p)
        return 0;
    b->data = p;
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    b->data[b->len] = '\0';
    return n;
}

int net_init(void)
{
    socBuffer = memalign(SOC_ALIGN, SOC_SIZE);
    if (!socBuffer || R_FAILED(socInit(socBuffer, SOC_SIZE)))
        return 0;
    socReady = 1;
    if (R_FAILED(sslcInit(0)))
        return 0;
    sslReady = 1;
    curlReady = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    return curlReady;
}

void net_exit(void)
{
    if (curlReady)
        curl_global_cleanup();
    if (sslReady)
        sslcExit();
    if (socReady)
        socExit();
    free(socBuffer);
}

int net_request(const char *method, const char *url, const char *bearer,
                const char *body, const char *content_type, char **out, long *status)
{
    CURL *curl;
    struct curl_slist *headers = NULL;
    Buf buf = {NULL, 0};
    CURLcode rc;
    char line[2048];

    *out = NULL;
    *status = 0;
    curl = curl_easy_init();
    if (!curl)
        return -1;

    if (bearer) {
        snprintf(line, sizeof line, "Authorization: Bearer %s", bearer);
        headers = curl_slist_append(headers, line);
    }
    if (content_type) {
        snprintf(line, sizeof line, "Content-Type: %s", content_type);
        headers = curl_slist_append(headers, line);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_CAINFO, CA_BUNDLE);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buf);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    if (body)
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body);

    rc = curl_easy_perform(curl);
    if (rc == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, status);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK) {
        free(buf.data);
        return -1;
    }
    *out = buf.data ? buf.data : strdup("");
    return *out ? 0 : -1;
}
