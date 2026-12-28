#pragma once

#include <stdint.h>

/*
 * HTTPS GET over libSceNet / libSceSsl / libSceHttp - the two things the app
 * fetches from GitHub (config.h REMOTE_*): a few hundred bytes of text (the
 * preset index, the update manifest, one game's .ini) and, when the user
 * accepts an update, the .prx and the .pkg.
 *
 * The shape is the toolchain's samples/net_http: load the NET / HTTP / SSL
 * sysmodules, sceNetInit -> sceNetPoolCreate -> sceSslInit -> sceHttpInit, then
 * per request a template, a connection, a GET and sceHttpReadData in a loop.
 * Everything is synchronous and single threaded, like the rest of the app: the
 * timeouts in config.h (6 s connect, 10 s read) are what keeps a console that
 * is offline from freezing the grid for a minute.
 *
 * TLS: the transport is HTTPS but the certificate chain is not pinned -
 * sceHttpsSetSslCallback() logs a verify error and carries on, the way the
 * toolchain sample does, because a PS4 whose clock is off rejects every chain
 * it is given. What guards the two files that end up on the console is the
 * sha256 in build/latest.txt (sha256.c, remote.c): a truncated or corrupted
 * download never reaches /data/GoldHEN/plugins or the package installer.
 * docs/remote.md spells that out.
 */

/* Results. NET_ERR_STATUS is the server answering with something other than
 * 200 - 404 for a title with no preset; *http_status (may be NULL) has it. */
#define NET_OK           0
#define NET_ERR_INIT    -1      /* no HTTP context (net_init failed)      */
#define NET_ERR_NET     -2      /* connect / send / read failed           */
#define NET_ERR_STATUS  -3      /* non-200 answer                         */
#define NET_ERR_BIG     -4      /* body bigger than the buffer / the cap  */
#define NET_ERR_IO      -5      /* could not write (or rename) the file   */

/* Called while net_save() streams: bytes so far, and the Content-Length when
 * the server sent one (-1 otherwise). Redraws the progress line, nothing else. */
typedef void (*net_progress_fn)(long got, long total, void *arg);

/* Bring the network up once. 0 = ready, -1 = nothing can be fetched. Idempotent. */
int net_init(void);

/* GET `url` into `buf` (NUL-terminated, at most max - 1 bytes). 0 on success. */
int net_get(const char *url, char *buf, int max, int *out_len, int *http_status);

/* GET `url` into the file `path`. The bytes go to "<path>.part" and the file is
 * renamed into place only when the whole body arrived, so a failed download
 * leaves no half file under `path` (the .part is removed). Refuses a body
 * larger than max_bytes. 0 on success. */
int net_save(const char *url, const char *path, long max_bytes, long *out_len,
             int *http_status, net_progress_fn progress, void *arg);

/* Tear the contexts down (only on exit; the app just exits instead). */
void net_term(void);
