// BLE GATT peripheral for the Meet Fob Chrome helper.
// Wire-compatible with google-meet/protocol/meet_fob_protocol.h.
// On HOST (simulator), NimBLE is omitted and state can be injected via console commands.
#include "meet_ble.h"

#include <string.h>
#include "esp_log.h"

static const char *TAG = "meet_ble";

static meet_ble_state_t s_state = {
    .status = MEET_FOB_STATUS_WAIT,
    .camera = MEET_FOB_CAM_UNKNOWN,
    .mode = MEET_FOB_MODE_FACE,
    .character = MEET_FOB_CHAR_LUMA,
};
static uint8_t s_last_cmd;
static meet_fob_sleep_config_t s_sleep_cfg;

#ifndef HOST

#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_uuid.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static uint16_t s_cmd_handle;
static uint16_t s_info_handle;
static uint16_t s_ota_ctrl_handle;
static uint16_t s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
static uint8_t s_own_addr_type;
static bool s_started;

/* NimBLE stores 128-bit UUIDs little-endian. */
static const ble_uuid128_t s_svc_uuid =
    BLE_UUID128_INIT(0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_cmd_uuid =
    BLE_UUID128_INIT(0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_status_uuid =
    BLE_UUID128_INIT(0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_info_uuid =
    BLE_UUID128_INIT(0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_config_uuid =
    BLE_UUID128_INIT(0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_ota_ctrl_uuid =
    BLE_UUID128_INIT(0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_ota_data_uuid =
    BLE_UUID128_INIT(0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_cal_uuid =
    BLE_UUID128_INIT(0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_pomo_uuid =
    BLE_UUID128_INIT(0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);
static const ble_uuid128_t s_call_info_uuid =
    BLE_UUID128_INIT(0x0a, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0xa0, 0x62, 0x6f,
                     0x46, 0x74, 0x65, 0x65, 0x4d, 0x7e);

void ble_store_config_init(void);
static int gap_event(struct ble_gap_event *event, void *arg);

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)conn_handle;
    (void)attr_handle;
    (void)arg;

    if (ctxt->op == BLE_GATT_ACCESS_OP_READ_CHR) {
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_status_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_STATUS_LEN];
            meet_fob_status_pkt_t pkt;
            taskENTER_CRITICAL(&s_lock);
            pkt.status = s_state.status;
            pkt.camera = s_state.camera;
            pkt.mode = s_state.mode;
            pkt.character = s_state.character;
            taskEXIT_CRITICAL(&s_lock);
            meet_fob_status_pack(&pkt, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_cmd_uuid.u) == 0) {
            uint8_t idle = 0;
            return os_mbuf_append(ctxt->om, &idle, sizeof(idle)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_info_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_INFO_LEN];
            meet_fob_info_t info = {
                .battery = MEET_FOB_BATT_UNKNOWN,
                .flags = MEET_FOB_INFO_FLAG_USB,
                .stage = MEET_FOB_SLEEP_ACTIVE,
                .fw_major = MEET_FOB_FW_MAJOR,
                .fw_minor = MEET_FOB_FW_MINOR,
                .fw_patch = MEET_FOB_FW_PATCH,
            };
            meet_fob_info_pack(&info, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_config_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_CONFIG_LEN];
            meet_fob_config_pack(&s_sleep_cfg, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_cal_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_CAL_LEN];
            meet_fob_calendar_t cal;
            taskENTER_CRITICAL(&s_lock);
            cal = s_state.cal;
            taskEXIT_CRITICAL(&s_lock);
            meet_fob_calendar_pack(&cal, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_pomo_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_POMO_LEN];
            meet_fob_pomo_t pomo;
            taskENTER_CRITICAL(&s_lock);
            pomo = s_state.pomo;
            taskEXIT_CRITICAL(&s_lock);
            meet_fob_pomo_pack(&pomo, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_call_info_uuid.u) == 0) {
            uint8_t packed[MEET_FOB_CALL_INFO_LEN];
            meet_fob_call_info_t ci;
            taskENTER_CRITICAL(&s_lock);
            ci = s_state.call_info;
            taskEXIT_CRITICAL(&s_lock);
            meet_fob_call_info_pack(&ci, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (ble_uuid_cmp(ctxt->chr->uuid, &s_ota_ctrl_uuid.u) == 0) {
            // OTA over BLE is disabled on figOS so the standalone Meet Fob image cannot overwrite figOS.
            uint8_t packed[MEET_FOB_OTA_STATUS_LEN];
            meet_fob_ota_status_t st = { .state = MEET_FOB_OTA_STATE_IDLE, .err = MEET_FOB_OTA_ERR_NONE };
            meet_fob_ota_status_pack(&st, packed);
            return os_mbuf_append(ctxt->om, packed, sizeof(packed)) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
        }
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        ble_uuid_cmp(ctxt->chr->uuid, &s_status_uuid.u) == 0) {
        uint8_t payload[80] = {
            MEET_FOB_STATUS_WAIT, MEET_FOB_CAM_UNKNOWN, MEET_FOB_MODE_FACE, MEET_FOB_CHAR_LUMA
        };
        uint16_t len = 0;
        meet_fob_status_pkt_t pkt;
        meet_fob_call_info_t ci;
        bool has_ci = false;
        if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 ||
            !meet_fob_status_ext_unpack(payload, len, &pkt, &ci, &has_ci)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        taskENTER_CRITICAL(&s_lock);
        s_state.status = pkt.status;
        s_state.camera = pkt.camera;
        s_state.mode = pkt.mode;
        s_state.character = pkt.character;
        if (has_ci) {
            s_state.call_info = ci;
            s_state.call_info_valid = true;
        }
        s_state.seq++;
        taskEXIT_CRITICAL(&s_lock);
        if (has_ci) {
            ESP_LOGI(TAG, "status=%u cam=%u mode=%u spk='%s' title='%s' people=%u flags=0x%02x",
                     (unsigned)pkt.status, (unsigned)pkt.camera, (unsigned)pkt.mode,
                     ci.speaker, ci.title, (unsigned)ci.participants, (unsigned)ci.flags);
        } else {
            ESP_LOGI(TAG, "status=%u cam=%u mode=%u char=%u",
                     (unsigned)pkt.status, (unsigned)pkt.camera,
                     (unsigned)pkt.mode, (unsigned)pkt.character);
        }
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        ble_uuid_cmp(ctxt->chr->uuid, &s_cal_uuid.u) == 0) {
        uint8_t payload[MEET_FOB_CAL_LEN] = { 0 };
        uint16_t len = 0;
        meet_fob_calendar_t cal;
        if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 ||
            !meet_fob_calendar_unpack(payload, len, &cal)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        taskENTER_CRITICAL(&s_lock);
        s_state.cal = cal;
        s_state.cal_valid = true;
        s_state.seq++;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "calendar '%s' in %d min", cal.title, (int)cal.minutes);
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        ble_uuid_cmp(ctxt->chr->uuid, &s_call_info_uuid.u) == 0) {
        uint8_t payload[MEET_FOB_CALL_INFO_LEN] = { 0 };
        uint16_t len = 0;
        meet_fob_call_info_t ci;
        if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 ||
            !meet_fob_call_info_unpack(payload, len, &ci)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        taskENTER_CRITICAL(&s_lock);
        s_state.call_info = ci;
        s_state.call_info_valid = true;
        s_state.seq++;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "call_info spk='%s' title='%s' people=%u flags=0x%02x",
                 ci.speaker, ci.title, (unsigned)ci.participants, (unsigned)ci.flags);
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        ble_uuid_cmp(ctxt->chr->uuid, &s_pomo_uuid.u) == 0) {
        uint8_t payload[MEET_FOB_POMO_LEN] = { 0 };
        uint16_t len = 0;
        meet_fob_pomo_t pomo;
        if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 ||
            !meet_fob_pomo_unpack(payload, len, &pomo)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        taskENTER_CRITICAL(&s_lock);
        s_state.pomo = pomo;
        s_state.pomo_valid = true;
        s_state.seq++;
        taskEXIT_CRITICAL(&s_lock);
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        ble_uuid_cmp(ctxt->chr->uuid, &s_config_uuid.u) == 0) {
        uint8_t payload[MEET_FOB_CONFIG_LEN] = { 0 };
        uint16_t len = 0;
        meet_fob_sleep_config_t cfg;
        if (ble_hs_mbuf_to_flat(ctxt->om, payload, sizeof(payload), &len) != 0 ||
            !meet_fob_config_unpack(payload, len, &cfg)) {
            return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
        }
        s_sleep_cfg = cfg;
        return 0;
    }

    if (ctxt->op == BLE_GATT_ACCESS_OP_WRITE_CHR &&
        (ble_uuid_cmp(ctxt->chr->uuid, &s_ota_ctrl_uuid.u) == 0 ||
         ble_uuid_cmp(ctxt->chr->uuid, &s_ota_data_uuid.u) == 0)) {
        return BLE_ATT_ERR_UNLIKELY;
    }

    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def s_gatt_svcs[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_svc_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {
                .uuid = &s_cmd_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_cmd_handle,
            },
            {
                .uuid = &s_status_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_info_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_info_handle,
            },
            {
                .uuid = &s_config_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE,
            },
            {
                .uuid = &s_ota_ctrl_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_ota_ctrl_handle,
            },
            {
                .uuid = &s_ota_data_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_cal_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_pomo_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_call_info_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            { 0 },
        },
    },
    { 0 },
};

static void advertise_now(void)
{
    struct ble_hs_adv_fields fields;
    memset(&fields, 0, sizeof(fields));
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name = (uint8_t *)MEET_FOB_DEVICE_NAME;
    fields.name_len = strlen(MEET_FOB_DEVICE_NAME);
    fields.name_is_complete = 1;
    fields.uuids128 = (ble_uuid128_t *)&s_svc_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&fields);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv fields rc=%d", rc);
        return;
    }

    struct ble_gap_adv_params params;
    memset(&params, 0, sizeof(params));
    params.conn_mode = BLE_GAP_CONN_MODE_UND;
    params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    params.itvl_min = 32;
    params.itvl_max = 48;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "adv start rc=%d", rc);
        return;
    }
    taskENTER_CRITICAL(&s_lock);
    s_state.advertising = true;
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
    ESP_LOGI(TAG, "advertising as %s", MEET_FOB_DEVICE_NAME);
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn_handle = event->connect.conn_handle;
            taskENTER_CRITICAL(&s_lock);
            s_state.connected = true;
            s_state.advertising = false;
            s_state.seq++;
            taskEXIT_CRITICAL(&s_lock);
            ESP_LOGI(TAG, "Chrome helper connected");
        } else {
            advertise_now();
        }
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        s_conn_handle = BLE_HS_CONN_HANDLE_NONE;
        taskENTER_CRITICAL(&s_lock);
        s_state.connected = false;
        s_state.status = MEET_FOB_STATUS_WAIT;
        s_state.camera = MEET_FOB_CAM_UNKNOWN;
        s_state.mode = MEET_FOB_MODE_FACE;
        memset(&s_state.call_info, 0, sizeof(s_state.call_info));
        s_state.call_info_valid = false;
        s_state.seq++;
        taskEXIT_CRITICAL(&s_lock);
        ESP_LOGI(TAG, "Chrome helper disconnected");
        advertise_now();
        return 0;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise_now();
        return 0;
    default:
        return 0;
    }
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) != 0) return;
    if (ble_hs_id_infer_auto(0, &s_own_addr_type) != 0) return;
    advertise_now();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "nimble reset reason=%d", reason);
}

static void host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void meet_ble_start(uint8_t initial_character)
{
    if (s_started) return;
    s_started = true;
    meet_fob_sleep_config_default(&s_sleep_cfg);
    meet_fob_pomo_idle(&s_state.pomo);
    s_state.character = meet_fob_character_valid(initial_character) ? initial_character : MEET_FOB_CHAR_LUMA;

    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "nimble_port_init failed: %d", (int)err);
        return;
    }
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(s_gatt_svcs) != 0 || ble_gatts_add_svcs(s_gatt_svcs) != 0) {
        ESP_LOGW(TAG, "gatt service registration failed");
        return;
    }
    (void)ble_svc_gap_device_name_set(MEET_FOB_DEVICE_NAME);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
}

bool meet_ble_poll(meet_ble_state_t *out, uint32_t *last_seq)
{
    if (!out || !last_seq) return false;
    bool changed = false;
    taskENTER_CRITICAL(&s_lock);
    if (s_state.seq != *last_seq) {
        *out = s_state;
        *last_seq = s_state.seq;
        changed = true;
    }
    taskEXIT_CRITICAL(&s_lock);
    return changed;
}

void meet_ble_send_cmd(uint8_t cmd)
{
    if (!meet_fob_cmd_valid(cmd)) return;
    s_last_cmd = cmd;
    if (s_conn_handle == BLE_HS_CONN_HANDLE_NONE) return;
    struct os_mbuf *om = ble_hs_mbuf_from_flat(&cmd, sizeof(cmd));
    if (!om) return;
    int rc = ble_gatts_notify_custom(s_conn_handle, s_cmd_handle, om);
    if (rc != 0) ESP_LOGW(TAG, "cmd notify rc=%d", rc);
}

void meet_ble_restart_adv(void)
{
    if (!s_started) return;
    if (!ble_gap_adv_active() && s_conn_handle == BLE_HS_CONN_HANDLE_NONE) {
        advertise_now();
    }
}

void meet_ble_set_character(uint8_t character)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.character = meet_fob_character_valid(character) ? character : MEET_FOB_CHAR_LUMA;
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
}

bool meet_ble_is_connected(void)
{
    return s_conn_handle != BLE_HS_CONN_HANDLE_NONE;
}

void meet_ble_inject_conn(bool connected)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.connected = connected;
    s_state.advertising = !connected;
    if (!connected) {
        s_state.status = MEET_FOB_STATUS_WAIT;
        s_state.camera = MEET_FOB_CAM_UNKNOWN;
        s_state.mode = MEET_FOB_MODE_FACE;
    }
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
}

void meet_ble_inject_status(uint8_t status, uint8_t camera, uint8_t mode, uint8_t character)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.connected = true;
    s_state.advertising = false;
    s_state.status = status;
    s_state.camera = camera;
    s_state.mode = mode;
    if (meet_fob_character_valid(character)) s_state.character = character;
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
}

void meet_ble_inject_calendar(int16_t minutes, const char *title)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.connected = true;
    s_state.mode = MEET_FOB_MODE_CALENDAR;
    s_state.cal.minutes = minutes;
    memset(s_state.cal.title, 0, sizeof(s_state.cal.title));
    if (title) strncpy(s_state.cal.title, title, sizeof(s_state.cal.title) - 1);
    s_state.cal_valid = true;
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
}

void meet_ble_inject_call_info(const char *speaker, const char *title, uint8_t participants, uint8_t flags)
{
    taskENTER_CRITICAL(&s_lock);
    s_state.connected = true;
    s_state.call_info.flags = flags;
    s_state.call_info.participants = participants;
    s_state.call_info.hands_count = (flags & MEET_FOB_CALL_FLAG_HAND_SELF) ? 1 : 0;
    memset(s_state.call_info.speaker, 0, sizeof(s_state.call_info.speaker));
    if (speaker) strncpy(s_state.call_info.speaker, speaker, sizeof(s_state.call_info.speaker) - 1);
    memset(s_state.call_info.title, 0, sizeof(s_state.call_info.title));
    if (title) strncpy(s_state.call_info.title, title, sizeof(s_state.call_info.title) - 1);
    s_state.call_info_valid = true;
    s_state.seq++;
    taskEXIT_CRITICAL(&s_lock);
}

#else // HOST simulator

void meet_ble_start(uint8_t initial_character)
{
    meet_fob_sleep_config_default(&s_sleep_cfg);
    meet_fob_pomo_idle(&s_state.pomo);
    s_state.advertising = true;
    s_state.character = meet_fob_character_valid(initial_character) ? initial_character : MEET_FOB_CHAR_LUMA;
    s_state.seq++;
}

bool meet_ble_poll(meet_ble_state_t *out, uint32_t *last_seq)
{
    if (!out || !last_seq) return false;
    if (s_state.seq == *last_seq) return false;
    *out = s_state;
    *last_seq = s_state.seq;
    return true;
}

void meet_ble_send_cmd(uint8_t cmd)
{
    if (!meet_fob_cmd_valid(cmd)) return;
    s_last_cmd = cmd;
    if (cmd == MEET_FOB_CMD_MEET_YES) { s_state.mode = MEET_FOB_MODE_MEET; s_state.seq++; }
    else if (cmd == MEET_FOB_CMD_MEET_NO || cmd == MEET_FOB_CMD_CAL_DISMISS) { s_state.mode = MEET_FOB_MODE_FACE; s_state.seq++; }
    ESP_LOGI(TAG, "sim ble cmd 0x%02x", (unsigned)cmd);
}

void meet_ble_restart_adv(void)
{
    if (!s_state.connected) {
        s_state.advertising = true;
        s_state.seq++;
    }
}

void meet_ble_set_character(uint8_t character)
{
    s_state.character = meet_fob_character_valid(character) ? character : MEET_FOB_CHAR_LUMA;
    s_state.seq++;
}

bool meet_ble_is_connected(void)
{
    return s_state.connected;
}

void meet_ble_inject_conn(bool connected)
{
    s_state.connected = connected;
    s_state.advertising = !connected;
    if (!connected) {
        s_state.status = MEET_FOB_STATUS_WAIT;
        s_state.camera = MEET_FOB_CAM_UNKNOWN;
        s_state.mode = MEET_FOB_MODE_FACE;
    }
    s_state.seq++;
}

void meet_ble_inject_status(uint8_t status, uint8_t camera, uint8_t mode, uint8_t character)
{
    s_state.connected = true;
    s_state.advertising = false;
    s_state.status = status;
    s_state.camera = camera;
    s_state.mode = mode;
    if (meet_fob_character_valid(character)) s_state.character = character;
    s_state.seq++;
}

void meet_ble_inject_calendar(int16_t minutes, const char *title)
{
    s_state.connected = true;
    s_state.mode = MEET_FOB_MODE_CALENDAR;
    s_state.cal.minutes = minutes;
    memset(s_state.cal.title, 0, sizeof(s_state.cal.title));
    if (title) strncpy(s_state.cal.title, title, sizeof(s_state.cal.title) - 1);
    s_state.cal_valid = true;
    s_state.seq++;
}

void meet_ble_inject_call_info(const char *speaker, const char *title, uint8_t participants, uint8_t flags)
{
    s_state.connected = true;
    s_state.call_info.flags = flags;
    s_state.call_info.participants = participants;
    s_state.call_info.hands_count = (flags & MEET_FOB_CALL_FLAG_HAND_SELF) ? 1 : 0;
    memset(s_state.call_info.speaker, 0, sizeof(s_state.call_info.speaker));
    if (speaker) strncpy(s_state.call_info.speaker, speaker, sizeof(s_state.call_info.speaker) - 1);
    memset(s_state.call_info.title, 0, sizeof(s_state.call_info.title));
    if (title) strncpy(s_state.call_info.title, title, sizeof(s_state.call_info.title) - 1);
    s_state.call_info_valid = true;
    s_state.seq++;
}

#endif

uint8_t meet_ble_last_cmd(void)
{
    return s_last_cmd;
}
