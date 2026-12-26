#pragma once

/* One line to /dev/klog (streamed to the PC by GoldHEN's klog server). */
void log_line(const char *level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define LOGI(...) log_line("I", __VA_ARGS__)
#define LOGE(...) log_line("E", __VA_ARGS__)
