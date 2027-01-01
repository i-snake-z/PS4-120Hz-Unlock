#pragma once

#include <stdint.h>

#include "config.h"
#include "store.h"

/*
 * Game icons for the tile grid. A title's icon0.png is decoded once with
 * stb_image (PNG only), box-filtered down to ICON_PX x ICON_PX and kept in a
 * small LRU cache: decoding a 512x512 PNG is far too slow to do while drawing
 * a frame, and the same icons come back every time a page is revisited.
 *
 * /user/appmeta is root-only on the console, so icon_prefetch() has to run
 * inside the GoldHEN credential window (goldhen.h); the caller owns that
 * window, exactly as it does for store_load(). The folders tried per title are
 * config.h's appmeta paths: internal storage first, then the `external` folder
 * (and the /mnt/ext0 drive) a game on extended storage lives in.
 */

/* Cached tile of `tid`: ICON_PX * ICON_PX opaque 0xAARRGGBB pixels, or NULL
 * when the title has no icon, it could not be decoded, or it was never looked
 * up. A title that failed once is not retried, so a missing icon costs one
 * failed open instead of one per frame. */
const uint32_t *icon_get(const char *tid);

/* Decode the icons of list[first..last] that are not in the cache yet, at most
 * `budget` of them (a failed title counts against the budget). Call this inside
 * the credential window. Returns the number of PNGs decoded. */
int icon_prefetch(const Title *list, int first, int last, int budget);

/* Drop every cached tile, e.g. after the title list was reloaded. */
void icon_reset(void);
