#include "csv.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

int csv_split(char *line, char **fields, int max_fields)
{
    int n = 0;
    char *p = line;
    bool in_quotes = false;

    if (!line) {
        return 0;
    }

    /* strip trailing CR/LF */
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
    if (len == 0) {
        return 0;
    }

    fields[n++] = p;
    while (*p) {
        char c = *p;
        if (c == '"') {
            if (in_quotes && p[1] == '"') {
                /* escaped quote: remove one */
                memmove(p, p + 1, strlen(p));
                p++;
            } else {
                in_quotes = !in_quotes;
                /* remove the quote character */
                memmove(p, p + 1, strlen(p));
                continue;
            }
        } else if (c == ',' && !in_quotes) {
            *p = '\0';
            if (n >= max_fields) {
                return -1;
            }
            fields[n++] = p + 1;
        }
        p++;
    }
    return n;
}

int csv_int(const char *s, int def)
{
    if (!s || !*s) {
        return def;
    }
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s) {
        return def;
    }
    return (int)v;
}

float csv_float(const char *s, float def)
{
    if (!s || !*s) {
        return def;
    }
    char *end = NULL;
    double v = strtod(s, &end);
    if (end == s) {
        return def;
    }
    return (float)v;
}
