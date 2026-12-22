#pragma once
#include <3ds.h>

/* Starts the socket, TLS and libcurl services. Returns 1 on success. */
int net_init(void);
void net_exit(void);

/* One HTTP request. `bearer` and `body` may be NULL. On success returns 0, stores the
 * response body in *out (free it) and the HTTP status code in *status. */
int net_request(const char *method, const char *url, const char *bearer,
                const char *body, const char *content_type, char **out, long *status);
