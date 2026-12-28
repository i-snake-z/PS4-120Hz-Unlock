#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * SHA-256 (FIPS 180-4), no dependencies - the digest the update check compares
 * a downloaded hz120.prx / .pkg against.
 *
 * build/latest.txt carries prx_sha256= and pkg_sha256=; the app hashes what it
 * downloaded and refuses to put a file in /data/GoldHEN/plugins (or hand it to
 * the package installer) unless the two agree. That is what catches a cut-off
 * download or a corrupted transfer: a truncated prx in the plugins folder would
 * be loaded into every title that lists it.
 *
 * It is plain C with no libc calls, so tools/uipreview.py builds the same file
 * on the PC and checks it against the standard test vectors before the preview
 * renders anything (tools/preview/preview.c, sha256_check()).
 */

void sha256(const void *data, size_t len, uint8_t out[32]);

/* Lowercase hex, 64 characters + NUL. */
void sha256_hex(const void *data, size_t len, char out[65]);
