#pragma once

#include <stddef.h>

/* Splits a CSV line in place. Handles double quotes and "" escapes.
 * Returns the number of fields found, or -1 if more than max_fields. */
int csv_split(char *line, char **fields, int max_fields);

int   csv_int(const char *s, int def);
float csv_float(const char *s, float def);
