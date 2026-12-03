#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

void        wifi_start(void);
bool        wifi_connected(void);
bool        wifi_has_ip(void);
int         wifi_rssi(void);
const char *wifi_ip(void);
const char *wifi_ssid(void);
void        wifi_reconnect(void);

/* ---- recovery mode ------------------------------------------------------
 * After WIFI_RECOVERY_AFTER consecutive failed attempts the clock opens its
 * own WPA2 setup network (APSTA), scans nearby networks every 12 s, retries
 * the saved network every 45 s, and leaves recovery on the first IP. */
#define WIFI_RECOVERY_AFTER 3
#define WIFI_SCAN_MAX       10

typedef struct {
    char    ssid[33];
    int8_t  rssi;
    uint8_t channel;
    uint8_t auth;          /* wifi_auth_mode_t */
} wifi_scan_ap_t;

bool        wifi_in_recovery(void);
int         wifi_fail_count(void);
int         wifi_outage_s(void);   /* seconds since this outage began, 0 if none */
int         wifi_scan_results(wifi_scan_ap_t *out, int max);  /* strongest first */
const char *wifi_setup_ssid(void);
const char *wifi_setup_pass(void);
const char *wifi_auth_name(uint8_t auth);
void        wifi_retry_now(void);
/* self-test: point STA at a bogus SSID (RAM only) for `secs`, then restore */
void        wifi_test_recovery(int secs);
/* validates, saves to NVS, reconnects; false + err on bad input */
bool        wifi_set_credentials(const char *ssid, const char *pass, char *err, size_t errlen);
