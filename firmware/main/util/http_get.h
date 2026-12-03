#pragma once

#include <stdbool.h>
#include <stddef.h>

/* Fetch a URL into buf (NUL-terminated). Returns bytes read, or -1. */
int http_get(const char *url, char *buf, size_t len);

/* Fetch a URL and call line_cb for each newline-delimited line.
 * line is NUL-terminated and modified in place. Return false from the
 * callback to stop early (not an error). Returns 0 on success, -1 on error. */
/* Download a URL straight to a file. Returns 0 on success, -1 on error. */
int http_get_file(const char *url, const char *path);

int http_get_lines(const char *url, bool (*line_cb)(char *line, void *ctx), void *ctx);
