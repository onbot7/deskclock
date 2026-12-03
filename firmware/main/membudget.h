#pragma once
#include <stdbool.h>
#include <stddef.h>

/* Heap budget shared by the two big transient users: outgoing HTTPS (TLS
 * handshake ~25 KB) and uploads from the apps (art, text lines, cards,
 * quotes). Running both at once emptied the heap and the clock crashed in
 * LVGL or froze with Wi-Fi starved. */

/* Start an HTTPS fetch if the heap has room for a handshake; false = try later. */
bool membudget_tls_begin(void);
void membudget_tls_end(void);

/* True if an upload needing `need` bytes must wait (TLS running, or it would
 * leave less than the floor Wi-Fi needs). */
bool membudget_upload_refused(size_t need);
