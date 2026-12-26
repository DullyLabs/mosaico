#include "../../common/device.h"
#include "../app/ui.h"
#include "wifi.h"
#include <esp_attr.h>
#include <esp_event.h>
#include <esp_netif.h>
#include <esp_wifi.h>
#include <nvs.h>
#include <stddef.h>
#include <string.h>

enum { NETWORKS = 12 };
// Where the access point was, kept through deep sleep: joining without a scan saves most of a second of radio.
RTC_DATA_ATTR static struct { uint8_t bssid[6], channel; } known;
static wifi_config_t trying;
static volatile bool ready, running, choosing, joining;
static volatile bool scanned, failed, joined;

// The joined network's name and password. The Wi-Fi driver would store them before knowing that they work.
#if !CONFIG_FAKE_HOME
static bool load_network(wifi_config_t *config) {
    nvs_handle_t nvs;
    bool ok = false;
    if (nvs_open("ha", NVS_READONLY, &nvs) == ESP_OK) {
        ok = !nvs_get_blob(nvs, "wifi", &config->sta.ssid, &(size_t){sizeof config->sta.ssid + sizeof config->sta.password});
        nvs_close(nvs);
    }
    return ok;
}
#endif
static void save_network(void) {
    nvs_handle_t nvs;
    if (nvs_open("ha", NVS_READWRITE, &nvs)) return;
    nvs_set_blob(nvs, "wifi", &trying.sta.ssid, sizeof trying.sta.ssid + sizeof trying.sta.password);
    nvs_commit(nvs);
    nvs_close(nvs);
}
_Static_assert(offsetof(wifi_sta_config_t, password) == sizeof((wifi_sta_config_t){}.ssid), "stored as one");

static bool use_network(void) {
    trying.sta.bssid_set = known.channel;
    trying.sta.channel = known.channel;
    memcpy(trying.sta.bssid, known.bssid, 6);
    trying.sta.scan_method = WIFI_FAST_SCAN;
    trying.sta.listen_interval = 3;
    return !esp_wifi_set_config(WIFI_IF_STA, &trying);
}

static void on_event(void *unused, esp_event_base_t base, int32_t id, void *data) {
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        wifi_ap_record_t ap;
        if (!esp_wifi_sta_get_ap_info(&ap)) { memcpy(known.bssid, ap.bssid, 6); known.channel = ap.primary; }
        if (joining) { save_network(); joining = choosing = false; joined = true; }
        if (running && !choosing) home_set_network(true);
        wake_ui();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (*trying.sta.ssid) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (!running) return;
        home_set_network(false);
        if (joining) { joining = false; failed = true; wake_ui(); return; }
        // A scan can't start while it was still connecting.
        if (choosing) { esp_wifi_scan_start(NULL, false); return; }
        // It may have moved to another channel or access point.
        if (known.channel) { known.channel = 0; use_network(); }
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) { scanned = choosing; wake_ui(); }
}

bool wifi_has_saved(void) {
#if CONFIG_FAKE_HOME
    return true;
#else
    wifi_config_t tmp;
    return load_network(&tmp);
#endif
}

bool wifi_start(void) {
    if (!ready) {
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        esp_netif_create_default_wifi_sta();
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&config));
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL);
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
        esp_wifi_set_mode(WIFI_MODE_STA);
        ready = true;
    }
    trying = (wifi_config_t){};
#if CONFIG_FAKE_HOME
    trying = (wifi_config_t){.sta.ssid = "emulator"};
    bool stored = true;
#else
    bool stored = load_network(&trying);
#endif
    if (stored) use_network(); else home_set_network(false);
    choosing = joining = false;
    running = true;
    esp_wifi_start();
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    return stored;
}

void wifi_stop(void) {
    running = false;
    esp_wifi_stop();
}

void platform_wifi_resume(void) {
    wifi_stop();
    wifi_start();
}

void platform_wifi_scan(void) {
    choosing = true;
    joining = false;
    home_set_network(false);
    esp_wifi_disconnect();
    esp_wifi_scan_start(NULL, false);
}

void platform_wifi_join(const char *name, const char *password) {
    if (joining) return;
    esp_wifi_scan_stop();
    trying = (wifi_config_t){};
    // Neither needs a closing zero when it fills its field.
    memcpy(trying.sta.ssid, name, strnlen(name, sizeof trying.sta.ssid));
    memcpy(trying.sta.password, password, strnlen(password, sizeof trying.sta.password));
    known.channel = 0;
    joining = true;
    if (!use_network() || esp_wifi_connect()) { joining = false; failed = true; wake_ui(); }
}

void wifi_poll(void) {
    if (joined) { joined = false; ui_go_home(); }
    if (failed) { failed = false; ui_wifi_failed(); }
    if (!scanned) return;
    scanned = false;
    static wifi_ap_record_t found[NETWORKS];
    const char *names[NETWORKS];
    uint16_t count = NETWORKS;
    int shown = 0;
    if (esp_wifi_scan_get_ap_records(&count, found)) count = 0;
    // Strongest first; one row per name.
    for (int i = 0; i < count; i++) {
        const char *name = (const char *)found[i].ssid;
        bool again = !*name;
        for (int j = 0; j < shown; j++) again = again || !strcmp(names[j], name);
        if (!again) names[shown++] = name;
    }
    ui_wifi_found(names, shown);
}
