#include "hid.h"
#include "ui.h"
#include "../../common/device.h"
#include <esp_log.h>
#include <esp_mac.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <host/ble_hs.h>
#include <host/util/util.h>
#include <nimble/nimble_port.h>
#include <nimble/nimble_port_freertos.h>
#include <services/gap/ble_svc_gap.h>
#include <services/gatt/ble_svc_gatt.h>

void ble_store_config_init(void);

#define NAME "Mosaico Trackpad"
enum { MOUSE = 1, KEYS, INFO, MAP, CONTROL, MOUSE_ID, KEYS_ID, PNP, BATTERY, MOUSE_SIZE = 7, RIGHT_COMMAND = 0x80 };

static const uint8_t map[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x85, MOUSE, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x02, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02, 0x95, 0x06, 0x81, 0x03,          // two buttons
    0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x16, 0x01, 0x80, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02, 0x81, 0x06,                      // X and Y, 16 bits each
    0x09, 0x38, 0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06, 0x05, 0x0C, 0x0A, 0x38, 0x02, 0x95, 0x01, 0x81, 0x06,    // the wheel, up and sideways
    0xC0, 0xC0,
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, KEYS, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0xC0,     // only Control, Shift, Option and Command
};
static uint16_t mouse_handle, keys_handle, connection = BLE_HS_CONN_HANDLE_NONE;
static volatile bool ready, paired, stopping;

static int answer(uint16_t c, uint16_t a, struct ble_gatt_access_ctxt *access, void *what) {
    static const uint8_t info[] = {0x11, 0x01, 0, 0x02}, mouse_id[] = {MOUSE, 1}, keys_id[] = {KEYS, 1}, pnp[] = {0x02, 0x3A, 0x30, 0x02, 0x40, 0x00, 0x01}, battery = 100, none[MOUSE_SIZE] = {0};
    if (access->op == BLE_GATT_ACCESS_OP_WRITE_CHR) return 0;
    const void *data = none;
    size_t size = 1;
    switch ((intptr_t)what) {
    case MOUSE: size = MOUSE_SIZE; break;
    case INFO: data = info; size = sizeof info; break;
    case MAP: data = map; size = sizeof map; break;
    case MOUSE_ID: data = mouse_id; size = sizeof mouse_id; break;
    case KEYS_ID: data = keys_id; size = sizeof keys_id; break;
    case PNP: data = pnp; size = sizeof pnp; break;
    case BATTERY: data = &battery; break;
    }
    return os_mbuf_append(access->om, data, size) ? BLE_ATT_ERR_INSUFFICIENT_RES : 0;
}

#define UUID(n) BLE_UUID16_DECLARE(n)
#define SAFE_READ (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC)
#define REPORT(what, handle, id) {.uuid = UUID(0x2A4D), .access_cb = answer, .arg = (void *)what, .val_handle = &handle, .flags = SAFE_READ | BLE_GATT_CHR_F_NOTIFY, \
    .descriptors = (struct ble_gatt_dsc_def[]){{.uuid = UUID(0x2908), .att_flags = BLE_ATT_F_READ | BLE_ATT_F_READ_ENC, .access_cb = answer, .arg = (void *)id}, {0}}}
static const struct ble_gatt_svc_def services[] = {
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = UUID(0x1812), .characteristics = (struct ble_gatt_chr_def[]){
        {.uuid = UUID(0x2A4A), .access_cb = answer, .arg = (void *)INFO, .flags = SAFE_READ},
        {.uuid = UUID(0x2A4B), .access_cb = answer, .arg = (void *)MAP, .flags = SAFE_READ},
        {.uuid = UUID(0x2A4C), .access_cb = answer, .arg = (void *)CONTROL, .flags = BLE_GATT_CHR_F_WRITE_NO_RSP},
        REPORT(MOUSE, mouse_handle, MOUSE_ID), REPORT(KEYS, keys_handle, KEYS_ID), {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = UUID(0x180A), .characteristics = (struct ble_gatt_chr_def[]){{.uuid = UUID(0x2A50), .access_cb = answer, .arg = (void *)PNP, .flags = BLE_GATT_CHR_F_READ}, {0}}},
    {.type = BLE_GATT_SVC_TYPE_PRIMARY, .uuid = UUID(0x180F), .characteristics = (struct ble_gatt_chr_def[]){{.uuid = UUID(0x2A19), .access_cb = answer, .arg = (void *)BATTERY, .flags = BLE_GATT_CHR_F_READ}, {0}}},
    {0},
};

static bool send(uint16_t handle, const void *report, int size) {
    struct os_mbuf *data = ready ? ble_hs_mbuf_from_flat(report, size) : NULL;
    return data && !ble_gatts_notify_custom(connection, handle, data);
}
bool hid_mouse(int buttons, int dx, int dy, int wheel, int pan) { return send(mouse_handle, (uint8_t[MOUSE_SIZE]){buttons, dx, dx >> 8, dy, dy >> 8, wheel, pan}, MOUSE_SIZE); }
bool hid_dictate(bool down) { return send(keys_handle, (uint8_t[]){down ? RIGHT_COMMAND : 0}, 1); }
hid_state_t hid_state(void) { return ready ? HID_READY : paired ? HID_AWAY : HID_NEW; }

static void advertise(void);
static int on_event(struct ble_gap_event *event, void *unused) {
    struct ble_gap_conn_desc peer;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status) { advertise(); break; }
        connection = event->connect.conn_handle;
        ble_gap_security_initiate(connection);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ready = false;
        connection = BLE_HS_CONN_HANDLE_NONE;
        ESP_LOGW("trackpad", "disconnected");
        if (!stopping) advertise();
        wake_ui();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ready = !event->enc_change.status;
        ESP_LOGW("trackpad", "%s", ready ? "connected" : "refused");
        // Not a count of the saved keys: other apps on this board save theirs in the same place.
        if (ready && !paired) { paired = true; remember("paired", true); }
        // 15 ms apart and a 6 s timeout are the least Apple allows. While nothing moves, it may miss 30 in a row and rest.
        if (ready) ble_gap_update_params(connection, &(struct ble_gap_upd_params){.itvl_min = 12, .itvl_max = 12, .latency = 30, .supervision_timeout = 600});
        wake_ui();
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING:      // the Mac has forgotten this one
        if (!ble_gap_conn_find(event->repeat_pairing.conn_handle, &peer)) ble_store_util_delete_peer(&peer.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_ADV_COMPLETE: advertise(); break;
    }
    return 0;
}
static void advertise(void) {
    const struct ble_hs_adv_fields fields = {.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP, .uuids16 = (ble_uuid16_t[]){BLE_UUID16_INIT(0x1812)}, .num_uuids16 = 1, .uuids16_is_complete = 1,
                                             .appearance = 0x03C2, .appearance_is_present = 1, .name = (const uint8_t *)NAME, .name_len = sizeof NAME - 1, .name_is_complete = 1};
    // 20 to 30 ms apart, for the Mac to find it soon after it wakes.
    const struct ble_gap_adv_params how = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN, .itvl_min = 32, .itvl_max = 48};
    int error = ble_gap_adv_set_fields(&fields);
    if (!error) error = ble_gap_adv_start(BLE_OWN_ADDR_RANDOM, NULL, BLE_HS_FOREVER, &how, on_event, NULL);
    if (error && error != BLE_HS_EALREADY) ESP_LOGE("trackpad", "not advertising: %d", error);
}
static void on_sync(void) {
    // An address of its own: another app on this board may be paired under the chip's, and a device must not take one for the other.
    uint8_t address[6];
    if (esp_read_mac(address, ESP_MAC_BT)) return;
    address[0] ^= 0x5A;
    address[5] |= 0xC0;
    if (!ble_hs_id_set_rnd(address)) advertise();
}
static void host(void *unused) { nimble_port_run(); nimble_port_freertos_deinit(); }

bool hid_start(void) {
    paired = recall("paired", false);
    if (nimble_port_init()) return false;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services)) return false;
    ble_svc_gap_device_name_set(NAME);
    ble_svc_gap_device_appearance_set(0x03C2);
    ble_store_config_init();
    nimble_port_freertos_init(host);
    return true;
}
void hid_stop(void) {
    stopping = true;
    if (connection == BLE_HS_CONN_HANDLE_NONE || ble_gap_terminate(connection, BLE_ERR_REM_USER_CONN_TERM)) return;
    for (int i = 0; i < 20 && connection != BLE_HS_CONN_HANDLE_NONE; i++) vTaskDelay(pdMS_TO_TICKS(10));
}
void hid_resume(void) { stopping = false; advertise(); }
