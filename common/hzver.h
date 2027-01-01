/*
 * hzver.h - the release number of the two pieces of this repo, in one place.
 *
 *   app     logs it as "hz120cfg 1.0.10 starting"     (app/hz120cfg/src/config.h,
 *                                                      APP_VERSION)
 *   plugin  writes it in its plugin_load line        (plugin/main.c)
 *   .pkg    carries the same release in PS4 form     (app/hz120cfg/Makefile,
 *                                                      VERSION := 01.10 ->
 *                                                      param.sfo APP_VER/VERSION)
 *   build/  the manifest the app's own update check reads
 *           (build/latest.txt, tools/mkbuild.py) - the same number, so the app
 *           can tell a newer build from its own HZ120_VERSION
 *
 * Nothing but the number lives here: no includes, no libc, so the PC preview
 * build (tools/uipreview.py, freestanding with stub headers) can use it too.
 * Bump all three together.
 */
#pragma once

#define HZ120_VERSION "1.0.10"
