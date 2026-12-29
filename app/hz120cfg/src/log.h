#pragma once

/* One line to /dev/klog (streamed to the PC by GoldHEN's klog server) - and,
 * once log_file_open() has a file, the same lines into it as well: the app's own
 * log (LOG_FILE, config.h) keeps what the klog had, on the console, without a
 * PC listening on port 3232. */
void log_line(const char *level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* Open `path` fresh ("wb": one file per run) and give it every line logged so
 * far, then each one as it is written. 0 = the file is there, -1 = it cannot be
 * written (klog only, as before). Only the first call that succeeds counts: a
 * second one would truncate what the run already wrote, so it is refused while
 * a file is open. */
int  log_file_open(const char *path);

#define LOGI(...) log_line("I", __VA_ARGS__)
#define LOGE(...) log_line("E", __VA_ARGS__)
