/*
 * hzver.h - the release number of the two pieces of this repo, in one place.
 *
 *   app     logs it as "hz120cfg 1.0.2 starting"      (app/hz120cfg/src/config.h,
 *                                                      APP_VERSION)
 *   plugin  writes it in its plugin_load line        (plugin/main.c)
 *   .pkg    carries the same release in PS4 form     (app/hz120cfg/Makefile,
 *                                                      VERSION := 01.02 ->
 *                                                      param.sfo APP_VER/VERSION)
 *
 * Nothing but the number lives here: no includes, no libc, so the PC preview
 * build (tools/uipreview.py, freestanding with stub headers) can use it too.
 * Bump all three together.
 */
#pragma once

#define HZ120_VERSION "1.0.2"
