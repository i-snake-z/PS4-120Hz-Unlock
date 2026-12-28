#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <orbis/Http.h>
#include <orbis/Net.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>

#include "config.h"
#include "log.h"
#include "net.h"

#define NET_POOL_SIZE 0x10000          /* sceNetPoolCreate: 64 KB            */
#define NET_UA        "PS4-120Hz-Unlock/" APP_VERSION " (PLAYSTATION 4)"
#define NET_CHUNK     65536            /* net_save() read block              */
#define HTTP_SUCCESS  1

/* The three contexts of the stack; negative = not up. */
static int32_t g_mem = -1, g_ssl = -1, g_http = -1;

/* sceHttpsSetSslCallback: 1 = go on with the connection. A verify error is
 * logged and accepted (net.h says why); the sha256 in the manifest, not the
 * chain, is what decides whether a download is used. */
static int32_t ssl_cb(int32_t libsslId, uint32_t verifyErr, void *const sslCert[],
                      int32_t certNum, void *userArg)
{
	(void)libsslId;
	(void)sslCert;
	(void)certNum;
	(void)userArg;
	if (verifyErr != 0)
		LOGI("net: TLS verify 0x%08X - accepted", verifyErr);
	return HTTP_SUCCESS;
}

int net_init(void)
{
	uint32_t u;

	if (g_http >= 0)
		return 0;

	/* The sysmodules have to be in before anything below them exists. Their
	 * return value differs between firmware (already-loaded is not an error
	 * the caller has to act on), so it is logged, not tested. */
	u = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
	LOGI("net: load NET   = 0x%08X", u);
	u = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
	LOGI("net: load HTTP  = 0x%08X", u);
	u = sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
	LOGI("net: load SSL   = 0x%08X", u);

	(void)sceNetInit();
	g_mem = sceNetPoolCreate("hz120net", NET_POOL_SIZE, 0);
	if (g_mem < 0) {
		LOGE("net: sceNetPoolCreate = 0x%08X", g_mem);
		return -1;
	}
	g_ssl = sceSslInit(SSL_POOLSIZE);
	if (g_ssl < 0) {
		LOGE("net: sceSslInit = 0x%08X", g_ssl);
		return -1;
	}
	g_http = sceHttpInit(g_mem, g_ssl, LIBHTTP_POOLSIZE);
	if (g_http < 0) {
		LOGE("net: sceHttpInit = 0x%08X", g_http);
		return -1;
	}
	LOGI("net: ready (mem %d, ssl %d, http %d)", g_mem, g_ssl, g_http);
	return 0;
}

/* Template -> connection -> GET, with the timeouts and the SSL callback on it.
 * *tpl / *conn / *req are handed back for the cleanup path (-1 where nothing
 * was created). 0 = the server answered; *status has the code. NET_ERR_NET on
 * a transport failure. */
static int net_open(const char *url, int32_t *tpl, int32_t *conn, int32_t *req,
                    int *status)
{
	int32_t r;

	*tpl = *conn = *req = -1;
	if (net_init() != 0)
		return NET_ERR_INIT;

	*tpl = sceHttpCreateTemplate(g_http, NET_UA, ORBIS_HTTP_VERSION_1_1, 1);
	if (*tpl < 0) {
		LOGE("net: sceHttpCreateTemplate = 0x%08X", *tpl);
		*tpl = -1;
		return NET_ERR_NET;
	}
	(void)sceHttpsSetSslCallback(*tpl, ssl_cb, NULL);
	(void)sceHttpSetConnectTimeOut(*tpl, NET_TIMEOUT_CONNECT);
	(void)sceHttpSetResolveTimeOut(*tpl, NET_TIMEOUT_CONNECT);

	*conn = sceHttpCreateConnectionWithURL(*tpl, url, 1);
	if (*conn < 0) {
		LOGE("net: connection = 0x%08X (%s)", *conn, url);
		*conn = -1;
		return NET_ERR_NET;
	}
	*req = sceHttpCreateRequestWithURL(*conn, ORBIS_METHOD_GET, url, 0);
	if (*req < 0) {
		LOGE("net: request = 0x%08X", *req);
		*req = -1;
		return NET_ERR_NET;
	}
	sceHttpSetRecvTimeOut(*req, NET_TIMEOUT_IO);
	(void)sceHttpSetSendTimeOut(*req, NET_TIMEOUT_IO);

	r = sceHttpSendRequest(*req, NULL, 0);
	if (r < 0) {
		LOGE("net: send = 0x%08X (%s)", r, url);
		return NET_ERR_NET;
	}
	r = sceHttpGetStatusCode(*req, status);
	if (r < 0) {
		LOGE("net: status = 0x%08X", r);
		return NET_ERR_NET;
	}
	return NET_OK;
}

static void net_close(int32_t tpl, int32_t conn, int32_t req)
{
	if (req >= 0)
		(void)sceHttpDeleteRequest(req);
	if (conn >= 0)
		(void)sceHttpDeleteConnection(conn);
	if (tpl >= 0)
		(void)sceHttpDeleteTemplate(tpl);
}

/* Content-Length of the answer, -1 when the server sent none. */
static long net_length(int32_t req)
{
	int32_t type = 0;
	size_t  len = 0;

	if (sceHttpGetResponseContentLength(req, &type, &len) < 0 ||
	    type != ORBIS_HTTP_CONTENTLEN_EXIST)
		return -1;
	return (long)len;
}

int net_get(const char *url, char *buf, int max, int *out_len, int *http_status)
{
	int32_t tpl, conn, req;
	int     status = 0, r, n = 0, code;

	if (out_len != NULL)
		*out_len = 0;
	if (http_status != NULL)
		*http_status = 0;
	if (max < 1)
		return NET_ERR_BIG;
	code = net_open(url, &tpl, &conn, &req, &status);
	if (http_status != NULL)
		*http_status = status;
	if (code != NET_OK) {
		net_close(tpl, conn, req);
		return code;
	}
	if (status != 200) {
		net_close(tpl, conn, req);
		return NET_ERR_STATUS;
	}

	code = NET_OK;
	while (n < max - 1) {
		r = sceHttpReadData(req, buf + n, (uint32_t)(max - 1 - n));
		if (r < 0) {
			code = NET_ERR_NET;
			break;
		}
		if (r == 0)
			break;
		n += r;
	}
	/* the buffer filled up: if one more byte is there, this was not the body */
	if (code == NET_OK && n == max - 1) {
		char extra;

		if (sceHttpReadData(req, &extra, 1) > 0) {
			LOGE("net: %s is bigger than %d bytes", url, max);
			code = NET_ERR_BIG;
		}
	}
	net_close(tpl, conn, req);
	if (code != NET_OK)
		return code;
	buf[n] = 0;
	if (out_len != NULL)
		*out_len = n;
	return NET_OK;
}

int net_save(const char *url, const char *path, long max_bytes, long *out_len,
             int *http_status, net_progress_fn progress, void *arg)
{
	static char buf[NET_CHUNK];
	char        part[160];
	int32_t     tpl, conn, req;
	int         status = 0, r, code;
	long        total, got = 0;
	FILE       *f;

	if (out_len != NULL)
		*out_len = 0;
	if (http_status != NULL)
		*http_status = 0;
	snprintf(part, sizeof(part), "%s.part", path);

	code = net_open(url, &tpl, &conn, &req, &status);
	if (http_status != NULL)
		*http_status = status;
	if (code != NET_OK) {
		net_close(tpl, conn, req);
		return code;
	}
	if (status != 200) {
		net_close(tpl, conn, req);
		return NET_ERR_STATUS;
	}
	total = net_length(req);
	if (max_bytes <= 0 || total > max_bytes) {
		LOGE("net: %s announces %ld bytes, cap is %ld", url, total, max_bytes);
		net_close(tpl, conn, req);
		return NET_ERR_BIG;
	}
	f = fopen(part, "wb");
	if (f == NULL) {
		LOGE("net: cannot write %s", part);
		net_close(tpl, conn, req);
		return NET_ERR_IO;
	}

	code = NET_OK;
	for (;;) {
		r = sceHttpReadData(req, buf, (uint32_t)sizeof(buf));
		if (r < 0) {
			LOGE("net: read = 0x%08X after %ld bytes", r, got);
			code = NET_ERR_NET;
			break;
		}
		if (r == 0)
			break;
		if (got + r > max_bytes) {
			LOGE("net: %s is bigger than %ld bytes", url, max_bytes);
			code = NET_ERR_BIG;
			break;
		}
		if (fwrite(buf, 1, (size_t)r, f) != (size_t)r) {
			code = NET_ERR_IO;
			break;
		}
		got += r;
		if (progress != NULL)
			progress(got, total, arg);
	}
	if (fclose(f) != 0 && code == NET_OK)
		code = NET_ERR_IO;
	net_close(tpl, conn, req);

	if (code == NET_OK && total >= 0 && got != total) {
		LOGE("net: short body, %ld of %ld bytes", got, total);
		code = NET_ERR_NET;
	}
	if (code != NET_OK) {
		remove(part);
		return code;
	}
	if (rename(part, path) != 0) {
		LOGE("net: cannot rename %s", part);
		remove(part);
		return NET_ERR_IO;
	}
	if (out_len != NULL)
		*out_len = got;
	return NET_OK;
}

void net_term(void)
{
	if (g_http >= 0)
		(void)sceHttpTerm(g_http);
	if (g_ssl >= 0)
		sceSslTerm();
	if (g_mem >= 0)
		sceNetPoolDestroy(g_mem);
	g_http = g_ssl = g_mem = -1;
}
