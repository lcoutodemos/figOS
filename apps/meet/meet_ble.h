#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "meet_fob_protocol.h"

typedef struct {
    bool connected;
    bool advertising;
    uint8_t status;
    uint8_t camera;
    uint8_t mode;
    uint8_t character;
    bool cal_valid;
    meet_fob_calendar_t cal;
    bool call_info_valid;
    meet_fob_call_info_t call_info;
    bool pomo_valid;
    meet_fob_pomo_t pomo;
    uint32_t seq;
} meet_ble_state_t;

/// Start the Meet Fob BLE GATT peripheral (no-op on host simulator).
void meet_ble_start(uint8_t initial_character);

/// Copy the latest BLE state snapshot if seq changed; returns true when updated.
bool meet_ble_poll(meet_ble_state_t *out, uint32_t *last_seq);

/// Send a 1-byte command notification to the Chrome helper (MEET_FOB_CMD_*).
void meet_ble_send_cmd(uint8_t cmd);

/// Restart BLE advertising (for pairing).
void meet_ble_restart_adv(void);

/// Remember the selected character for status reads.
void meet_ble_set_character(uint8_t character);

/// True while the Chrome helper is connected over BLE.
bool meet_ble_is_connected(void);

/// Update simulated state (used by console commands and scenarios).
void meet_ble_inject_conn(bool connected);
void meet_ble_inject_status(uint8_t status, uint8_t camera, uint8_t mode, uint8_t character);
void meet_ble_inject_calendar(int16_t minutes, const char *title);
void meet_ble_inject_call_info(const char *speaker, const char *title, uint8_t participants, uint8_t flags);
uint8_t meet_ble_last_cmd(void);
