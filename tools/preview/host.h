#pragma once

/* What tools/preview/host.c offers the preview program. */
int      host_write_file(const char *path, const void *data, unsigned len);
unsigned host_read_file(const char *path, void *buf, unsigned max);
