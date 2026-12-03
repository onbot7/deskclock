#include "wifi.h"
#include "evlog.h"
#include "nvs.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "mdns.h"
#include "app_state.h"
#include "config.h"
#include "time_sync.h"
#include "version.h"
#include "esp_random.h"
#include "esp_mac.h"
#include "freertos/FreeRTOS.h"

#if CONFIG_DESKCLOCK_QEMU
#include "esp_eth.h"
#else
#include "esp_wifi.h"
#endif

static const char *TAG = "wifi";

static esp_netif_t *s_netif;
static volatile bool s_connected;
static volatile bool s_has_ip;
static char s_ip[16] = "0.0.0.0";
static bool s_mdns_started;

static volatile bool s_recovery;
static volatile int  s_fails;
static int64_t s_fail_since_us;      /* first failure of the current outage */
static int8_t s_ok_ever = -1;        /* saved network ever worked (NVS "wifi"/"ok") */

/* Once the saved network has worked, a drop is the router's (reboot, key
 * refresh, lease) and the clock just keeps retrying it: opening the setup
 * hotspot on channel 1 made the single radio fight the router's channel
 * and turned blips into long outages. The hotspot still opens at first
 * setup (3 failures), and after 20 minutes of failures (a changed router). */
static bool ok_ever(void)
{
    if (s_ok_ever < 0) {
        nvs_handle_t h;
        uint8_t v = 0;
        if (nvs_open("wifi", NVS_READONLY, &h) == ESP_OK) {
            nvs_get_u8(h, "ok", &v);
            nvs_close(h);
        }
        s_ok_ever = v ? 1 : 0;
    }
    return s_ok_ever == 1;
}

static void set_ok_ever(bool on)
{
    if (s_ok_ever == (on ? 1 : 0)) {
        return;
    }
    s_ok_ever = on ? 1 : 0;
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "ok", on ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
}
static char s_setup_ssid[20] = "";
static char s_setup_pass[12] = "";
static wifi_scan_ap_t s_scan[WIFI_SCAN_MAX];
static int s_scan_n;
static portMUX_TYPE s_scan_lock = portMUX_INITIALIZER_UNLOCKED;

bool wifi_in_recovery(void) { return s_recovery; }
int wifi_fail_count(void) { return s_fails; }
int wifi_outage_s(void)
{
    return s_fail_since_us ? (int)((esp_timer_get_time() - s_fail_since_us) / 1000000) : 0;
}
const char *wifi_setup_ssid(void) { return s_setup_ssid; }
const char *wifi_setup_pass(void) { return s_setup_pass; }

int wifi_scan_results(wifi_scan_ap_t *out, int max)
{
    taskENTER_CRITICAL(&s_scan_lock);
    int n = s_scan_n < max ? s_scan_n : max;
    memcpy(out, s_scan, sizeof(wifi_scan_ap_t) * (size_t)n);
    taskEXIT_CRITICAL(&s_scan_lock);
    return n;
}

const char *wifi_auth_name(uint8_t a)
{
    switch (a) {
    case 0: return "open";
    case 1: return "WEP";
    case 2: return "WPA";
    case 3: return "WPA2";
    case 4: return "WPA/WPA2";
    case 5: return "WPA2-ENT";
    case 6: return "WPA3";
    case 7: return "WPA2/WPA3";
    default: return "secured";
    }
}

static void start_mdns(void)
{
    if (s_mdns_started) {
        return;
    }
    esp_err_t err = mdns_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "mdns_init: %s", esp_err_to_name(err));
        return;
    }
    mdns_hostname_set(g_cfg.hostname);
    mdns_instance_name_set("Desk Clock");
    mdns_service_add(NULL, "_deskclock", "_tcp", CONFIG_DESKCLOCK_API_PORT, NULL, 0);
    mdns_txt_item_t txt[2] = {
        { "api", "1" },
        { "fw", FW_VERSION },
    };
    mdns_service_txt_set("_deskclock", "_tcp", txt, 2);
    s_mdns_started = true;
    ESP_LOGI(TAG, "mDNS %s.local up", g_cfg.hostname);
}

static void handle_got_ip(const ip_event_got_ip_t *e)
{
    snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
    s_connected = true;
    s_has_ip = true;
    s_fails = 0;
    s_fail_since_us = 0;
    set_ok_ever(true);
    evlog_add(EV_GOT_IP, 0);
    app_state_set_net(NET_ONLINE);
    ESP_LOGI(TAG, "got ip %s rssi=%d", s_ip, wifi_rssi());
    start_mdns();
    time_sync_start();
}

static void handle_link_down(const char *why)
{
    s_connected = false;
    s_has_ip = false;
    snprintf(s_ip, sizeof(s_ip), "0.0.0.0");
    app_state_set_net(NET_OFFLINE);
    ESP_LOGW(TAG, "%s, retrying", why);
}

#if CONFIG_DESKCLOCK_QEMU

/* QEMU has no Wi-Fi peripheral. Espressif's QEMU fork emulates an OpenCores
 * Ethernet controller instead ("-nic user,model=open_eth", which idf.py adds
 * by default), so the QEMU build gets its network from there. Everything above
 * this point - IP event -> mDNS -> SNTP -> HTTP server - is unchanged. */

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == ETH_EVENT) {
        switch (id) {
        case ETHERNET_EVENT_CONNECTED:
            s_connected = true;
            app_state_set_net(NET_CONNECTING);
            ESP_LOGI(TAG, "ethernet link up");
            break;
        case ETHERNET_EVENT_DISCONNECTED:
            handle_link_down("ethernet link down");
            break;
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
        handle_got_ip((const ip_event_got_ip_t *)data);
    }
}

void wifi_start(void)
{
    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    s_netif = esp_netif_new(&netif_cfg);
    esp_netif_set_hostname(s_netif, g_cfg.hostname);

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    phy_cfg.autonego_timeout_ms = 100;
    esp_eth_mac_t *mac = esp_eth_mac_new_openeth(&mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_dp83848(&phy_cfg);
    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);

    esp_eth_handle_t eth = NULL;
    ESP_ERROR_CHECK(esp_eth_driver_install(&eth_cfg, &eth));
    ESP_ERROR_CHECK(esp_netif_attach(s_netif, esp_eth_new_netif_glue(eth)));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(ETH_EVENT, ESP_EVENT_ANY_ID,
                                                        &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP,
                                                        &event_handler, NULL, NULL));

    ESP_ERROR_CHECK(esp_eth_start(eth));
    ESP_LOGI(TAG, "QEMU build: openeth, Wi-Fi not emulated");
    app_state_set_net(NET_CONNECTING);
}

void wifi_reconnect(void)
{
}

/* QEMU has no radio: a plausible, slowly wandering signal so the system
 * slide and the signal bars look like they do on a real clock */
int wifi_rssi(void)
{
    int t = (int)(esp_timer_get_time() / 4000000) % 8;
    static const int8_t walk[8] = { -52, -53, -51, -54, -55, -53, -52, -50 };
    return walk[t];
}

void wifi_retry_now(void) {}
void wifi_test_recovery(int secs)
{
    /* QEMU has no radio: fake a recovery screen so the UI can be checked */
    (void)secs;
    static const wifi_scan_ap_t fake[3] = {
        { "HomeNetwork", -48, 8, 3 }, { "Upstairs-5G", -67, 11, 7 }, { "CoffeeShop Guest", -81, 1, 0 },
    };
    taskENTER_CRITICAL(&s_scan_lock);
    memcpy(s_scan, fake, sizeof(fake));
    s_scan_n = 3;
    taskEXIT_CRITICAL(&s_scan_lock);
    snprintf(s_setup_ssid, sizeof(s_setup_ssid), "deskclock-e3b1");
    snprintf(s_setup_pass, sizeof(s_setup_pass), "48203917");
    s_fails = 3;
    s_recovery = true;
    app_state_set_net(NET_OFFLINE);
}
bool wifi_set_credentials(const char *ssid, const char *pass, char *err, size_t errlen)
{
    (void)ssid; (void)pass;
    snprintf(err, errlen, "no Wi-Fi in QEMU");
    return false;
}

#else /* real hardware */

static esp_timer_handle_t s_retry_timer;

static void retry_cb(void *arg)
{
    (void)arg;
    if (!s_connected) {
        esp_wifi_connect();
    }
}

static void schedule_retry(int ms)
{
    if (!s_retry_timer) {
        const esp_timer_create_args_t args = {
            .callback = retry_cb,
            .name = "wifi_retry",
        };
        esp_timer_create(&args, &s_retry_timer);
    }
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, (uint64_t)ms * 1000);
}

static esp_timer_handle_t s_scan_timer;

static void scan_cb(void *arg)
{
    (void)arg;
    if (!s_recovery) return;
    wifi_scan_config_t sc = { .show_hidden = false };
    esp_wifi_scan_start(&sc, false);      /* busy while connecting: just skip */
}

static void scan_done(void)
{
    uint16_t n = WIFI_SCAN_MAX;
    static wifi_ap_record_t rec[WIFI_SCAN_MAX];   /* static: event task stack */
    if (esp_wifi_scan_get_ap_records(&n, rec) != ESP_OK) return;
    taskENTER_CRITICAL(&s_scan_lock);
    s_scan_n = 0;
    for (int i = 0; i < n && s_scan_n < WIFI_SCAN_MAX; i++) {
        if (!rec[i].ssid[0]) continue;
        wifi_scan_ap_t *a = &s_scan[s_scan_n++];
        snprintf(a->ssid, sizeof(a->ssid), "%s", (const char *)rec[i].ssid);
        a->rssi = rec[i].rssi;
        a->channel = rec[i].primary;
        a->auth = (uint8_t)rec[i].authmode;
    }
    taskEXIT_CRITICAL(&s_scan_lock);           /* records arrive sorted by RSSI */
}

static void enter_recovery(void)
{
    if (s_recovery) return;
    s_recovery = true;
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_setup_ssid, sizeof(s_setup_ssid), "deskclock-%02x%02x", mac[4], mac[5]);
    snprintf(s_setup_pass, sizeof(s_setup_pass), "%08lu",
             (unsigned long)(esp_random() % 100000000UL));
    wifi_config_t ap = { 0 };
    memcpy(ap.ap.ssid, s_setup_ssid, strlen(s_setup_ssid));
    ap.ap.ssid_len = strlen(s_setup_ssid);
    memcpy(ap.ap.password, s_setup_pass, strlen(s_setup_pass));
    ap.ap.authmode = WIFI_AUTH_WPA2_PSK;
    ap.ap.max_connection = 2;
    ap.ap.channel = 1;
    static esp_netif_t *ap_netif;
    if (!ap_netif) ap_netif = esp_netif_create_default_wifi_ap();
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap);
    app_state_set_mode(APP_PROVISION);
    evlog_add(EV_HOTSPOT_ON, (uint32_t)s_fails);
    if (!s_scan_timer) {
        const esp_timer_create_args_t a = { .callback = scan_cb, .name = "wifi_scan" };
        esp_timer_create(&a, &s_scan_timer);
    }
    esp_timer_start_periodic(s_scan_timer, 12000000ULL);
    scan_cb(NULL);
    ESP_LOGW(TAG, "RECOVERY after %d failures: setup AP %s (192.168.4.1)", s_fails, s_setup_ssid);
}

static void leave_recovery(void)
{
    if (!s_recovery) return;
    s_recovery = false;
    if (s_scan_timer) esp_timer_stop(s_scan_timer);
    esp_wifi_set_mode(WIFI_MODE_STA);
    evlog_add(EV_HOTSPOT_OFF, 0);
    ESP_LOGI(TAG, "left recovery");
}

void wifi_retry_now(void)
{
    esp_wifi_disconnect();
    esp_wifi_connect();
}

static void apply_sta(const char *ssid, const char *pass)
{
    wifi_config_t wc = { 0 };
    size_t ls = strlen(ssid), lp = strlen(pass);
    memcpy(wc.sta.ssid, ssid, ls > 32 ? 32 : ls);
    if (lp) memcpy(wc.sta.password, pass, lp > 63 ? 63 : lp);
    wc.sta.threshold.authmode = lp ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
}

static void restore_cb(void *arg)
{
    (void)arg;
    ESP_LOGW(TAG, "recovery self-test: restoring saved network");
    apply_sta(g_cfg.wifi_ssid, g_cfg.wifi_pass);
    s_fails = 0;
    wifi_retry_now();
}

static void hotspot_cb(void *arg)
{
    (void)arg;
    enter_recovery();
}

void wifi_test_recovery(int secs)
{
    static esp_timer_handle_t t;
    if (!t) {
        const esp_timer_create_args_t a = { .callback = restore_cb, .name = "wifi_rtest" };
        esp_timer_create(&a, &t);
    }
    /* preview both screens: "No Wi-Fi" first, the setup hotspot after a
     * third of the time (a known-good network never opens it this fast) */
    static esp_timer_handle_t h;
    if (!h) {
        const esp_timer_create_args_t a = { .callback = hotspot_cb, .name = "wifi_rtest_ap" };
        esp_timer_create(&a, &h);
    }
    ESP_LOGW(TAG, "recovery self-test for %d s (saved credentials untouched)", secs);
    apply_sta("deskclock-selftest-none", "");
    esp_timer_stop(t);
    esp_timer_start_once(t, (uint64_t)secs * 1000000ULL);
    esp_timer_stop(h);
    esp_timer_start_once(h, (uint64_t)secs * 1000000ULL / 3);
    wifi_retry_now();
}

bool wifi_set_credentials(const char *ssid, const char *pass, char *err, size_t errlen)
{
    size_t ls = ssid ? strlen(ssid) : 0, lp = pass ? strlen(pass) : 0;
    if (ls < 1 || ls > 32) { snprintf(err, errlen, "ssid 1..32 chars"); return false; }
    if (lp != 0 && (lp < 8 || lp > 63)) { snprintf(err, errlen, "password empty or 8..63 chars"); return false; }
    snprintf(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), "%s", ssid);
    snprintf(g_cfg.wifi_pass, sizeof(g_cfg.wifi_pass), "%s", pass ? pass : "");
    config_save();
    wifi_config_t wc = { 0 };
    memcpy(wc.sta.ssid, ssid, ls);
    if (lp) memcpy(wc.sta.password, pass, lp);
    wc.sta.threshold.authmode = lp ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    s_fails = 0;
    s_fail_since_us = 0;
    set_ok_ever(false);
    ESP_LOGI(TAG, "new credentials saved, reconnecting");   /* never log the network or password */
    wifi_retry_now();
    return true;
}

static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_SCAN_DONE:
            scan_done();
            break;
        case WIFI_EVENT_STA_START:
            esp_wifi_connect();
            break;
        case WIFI_EVENT_STA_CONNECTED:
            s_connected = true;
            app_state_set_net(NET_CONNECTING);
            ESP_LOGI(TAG, "associated");
            break;
        case WIFI_EVENT_STA_DISCONNECTED: {
            wifi_event_sta_disconnected_t *d = (wifi_event_sta_disconnected_t *)data;
            handle_link_down("disconnected");
            if (d) {
                ESP_LOGW(TAG, "reason=%d", d->reason);
            }
            /* one log entry per outage, not per retry */
            if (s_fails == 0) {
                evlog_add(EV_WIFI_DISC, d ? d->reason : 0);
            }
            int64_t now = esp_timer_get_time();
            if (s_fail_since_us == 0) {
                s_fail_since_us = now;
            }
            ++s_fails;
            bool hotspot = ok_ever() ? now - s_fail_since_us > 20LL * 60 * 1000000
                                     : s_fails >= WIFI_RECOVERY_AFTER;
            if (!s_recovery && hotspot) {
                enter_recovery();
            }
            /* recovery: slow, so scans and the setup AP are not starved;
             * otherwise back off 2, 4, 8, 16, 30 s and keep trying */
            int backoff = s_fails < 5 ? 2000 << (s_fails - 1) : 30000;
            schedule_retry(s_recovery ? 45000 : (backoff > 30000 ? 30000 : backoff));
            break;
        }
        default:
            break;
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        leave_recovery();
        handle_got_ip((const ip_event_got_ip_t *)data);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        /* DHCP lease not renewed: lwIP keeps asking; show offline meanwhile */
        evlog_add(EV_LOST_IP, 0);
        handle_link_down("lost IP");
    }
}

void wifi_start(void)
{
    s_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_netif, g_cfg.hostname);

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                        &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                        &event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP,
                                                        &event_handler, NULL, NULL));

    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    size_t n = strlen(g_cfg.wifi_ssid);
    if (n >= sizeof(wc.sta.ssid)) {
        n = sizeof(wc.sta.ssid) - 1;
    }
    memcpy(wc.sta.ssid, g_cfg.wifi_ssid, n);
    n = strlen(g_cfg.wifi_pass);
    if (n >= sizeof(wc.sta.password)) {
        n = sizeof(wc.sta.password) - 1;
    }
    memcpy(wc.sta.password, g_cfg.wifi_pass, n);
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    /* Wall powered: no modem sleep. With it the radio dozed between beacons
     * and long uploads (cover art) stalled for 10-20 s, often to a reset. */
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "STA starting");
    app_state_set_net(NET_CONNECTING);
}

void wifi_reconnect(void)
{
    esp_wifi_disconnect();
    esp_wifi_connect();
}

int wifi_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        return ap.rssi;
    }
    return -127;
}

#endif /* CONFIG_DESKCLOCK_QEMU */

bool wifi_connected(void)
{
    return s_connected;
}

bool wifi_has_ip(void)
{
    return s_has_ip;
}

const char *wifi_ip(void)
{
    return s_ip;
}

const char *wifi_ssid(void)
{
#if CONFIG_DESKCLOCK_QEMU
    if (!g_cfg.wifi_ssid[0]) {
        return "HomeNetwork";            /* ethernet underneath; looks like the real thing */
    }
#endif
    return g_cfg.wifi_ssid;
}
