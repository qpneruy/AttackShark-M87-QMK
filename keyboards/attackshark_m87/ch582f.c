// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ch582f.h"
#include <string.h>
#include "SN32F240B.h"
#include "ch582f_protocol.h"
#include "ch582f_uart.h"
#include "hfd2201kba.h"
#include "host.h"
#include "keyboard.h"
#include "timer.h"
#include "wait.h"

// Raw 8-byte 0xA1 payload is copied straight out of report_keyboard_t.
_Static_assert(sizeof(report_keyboard_t) == 8, "report_keyboard_t must not carry a report_id");

#define BT_HOLD_TIMEOUT_MS         2000u
#define CH582F_BOOT_SYNC_MS        1800u
#define CH582F_SW_DEBOUNCE_MS      35u
#define CH582F_PAIRING_TIMEOUT_MS  120000u
#define CH582F_CRITICAL_SLEEP_MS   15000u

extern host_driver_t chibios_driver;
extern void          last_matrix_activity_trigger(void);

static struct {
    bool     sleeping;
    uint8_t  host_led_state;
    uint8_t  battery_percent;
    bool     is_connected;
    bool     is_pairing;
    bool     low_battery;
    bool     critical_battery;
    uint32_t wireless_state_timer;
} ch582f_state = {
    .battery_percent = 100
};

static connect_mode_t conn_mode              = M87_WIRED_MODE;
static bt_profile_t   bt_profile             = M87_BT_PRF_1;

static uint32_t       last_tx_time           = 0;
static uint32_t       critical_battery_timer = 0;
static uint64_t       last_keyboard_rep      = UINT64_MAX;
static uint8_t        last_nkro_bits[CH582F_NKRO_BYTES];
static bool           nkro_active            = false;

static connect_mode_t last_sw_mode           = M87_WIRED_MODE;
static bool           sw_debouncing          = false;
static uint16_t       sw_timer               = 0;

static bool           boot_sync_pending      = false;
static uint16_t       boot_sync_timer        = 0;

static struct {
    keypos_t pos;
    uint8_t  prf; // 0 = inactive, 1..3 = BT1..3
    bool     triggered;
} bt_press;
static uint16_t       bt_press_timer         = 0;

static uint8_t        pairing_step           = 0;
static uint16_t       pairing_step_timer     = 0;

static const uint8_t name_pkt[] = {
    CH582F_CMD_DEVICE_NAME, 12, 'M', '8', '7', ' ', 'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd', 0xC2
};
static const uint8_t pair_pkt[] = {
    CH582F_CMD_CONTROL,
    CH582F_CTRL_PAIRING_START,
    (uint8_t)(CH582F_CMD_CONTROL + CH582F_CTRL_PAIRING_START)
};
// 0xAB payloads (stock ROM 0x027C / 0x0324), sent only in 2.4G mode while connected.
static const uint8_t notify_24g_sleep[] = {CH582F_CMD_CONTROL, 0xFE, 0x02};
static const uint8_t notify_24g_wake[]  = {CH582F_CMD_CONTROL, 0xFF, 0x01};

static void           ch582f_transport_mode(connect_mode_t n_mode);
static void           ch582f_set_bt_profile(bt_profile_t profile);
static void           ch582f_start_pairing(void);
static void           ch582f_reset_reports(void);
static uint8_t        ch582f_mode_ctrl_code(connect_mode_t mode);
static void           ch582f_write_frame(uint8_t cmd, const uint8_t *data, uint8_t len);
static void           ch582f_send_report(uint8_t cmd, const uint8_t *data, uint8_t len);
static void           ch582f_send_sys_cmd(uint8_t code);
static void           ch582f_handle_rx_packet(uint8_t header, uint8_t param, bool is_ack);
static void           ch582f_send_a1(report_keyboard_t *report);
static void           ch582f_wake_if_needed(void);
static connect_mode_t get_hardware_switch_mode(void);

static uint8_t        ch582f_driver_leds(void);
static void           ch582f_send_keyboard(report_keyboard_t *report);
static void           ch582f_driver_send_nkro(report_nkro_t *report);
static void           ch582f_driver_send_mouse(report_mouse_t *report);
static void           ch582f_driver_send_extra(report_extra_t *report);
static void           ch582f_driver_send_raw_hid(uint8_t *data, uint8_t length);

static const host_driver_t ch582f_host_driver = {
    .keyboard_leds = ch582f_driver_leds,
    .send_keyboard = ch582f_send_keyboard,
    .send_nkro     = ch582f_driver_send_nkro,
    .send_mouse    = ch582f_driver_send_mouse,
    .send_extra    = ch582f_driver_send_extra,
    .send_raw_hid  = ch582f_driver_send_raw_hid
};

static uint8_t ch582f_mode_ctrl_code(const connect_mode_t mode) {
    if (mode == M87_WIRED_MODE) {
        return CH582F_CTRL_MODE_WIRED;
    }
    if (mode == M87_24G_MODE) {
        return CH582F_CTRL_MODE_24G;
    }
    return (uint8_t)(CH582F_CTRL_MODE_BT1 + (uint8_t)bt_profile);
}

// [cmd, data..., (uint8_t)(cmd + sum(data))]
static void ch582f_write_frame(const uint8_t cmd, const uint8_t *data, const uint8_t len) {
    uint8_t frame[16];
    uint8_t n   = (len <= 14u) ? len : 14u;
    uint8_t sum = cmd;
    frame[0]    = cmd;
    for (uint8_t i = 0u; i < n; i++) {
        sum          += data[i];
        frame[i + 1]  = data[i];
    }
    frame[n + 1] = sum;
    uart2_write_buf_fast(frame, (uint8_t)(n + 2u));
}

// HID report path: wireless only, wakes the CH582F first.
static void ch582f_send_report(const uint8_t cmd, const uint8_t *data, const uint8_t len) {
    if (conn_mode == M87_WIRED_MODE) {
        return;
    }
    ch582f_wake_if_needed();
    ch582f_write_frame(cmd, data, len);
    last_tx_time = timer_read32();
}

static void ch582f_send_sys_cmd(const uint8_t code) {
    ch582f_write_frame(CH582F_CMD_CONTROL, &code, 1u);
}

static void ch582f_reset_reports(void) {
    clear_keyboard();
    nkro_active       = false;
    last_keyboard_rep = UINT64_MAX;
    memset(last_nkro_bits, 0xFF, sizeof(last_nkro_bits));
}

void ch582f_init(const uint8_t initial_bt_profile) {
    // P0.2, P0.6, P0.7 = Inputs (Pull-up for BT/2.4G slide switch, Floating for VBUS sense)
    SN_GPIO0->MODE &= ~((1u << PIN_SWITCH_BT) | (1u << PIN_SWITCH_24G) | (1u << PIN_VBUS));
    SN_GPIO0->CFG  &= ~(CFG_MASK(PIN_SWITCH_BT) | CFG_MASK(PIN_SWITCH_24G) | CFG_MASK(PIN_VBUS));
    SN_GPIO0->CFG  |= CFG_SET(PIN_VBUS, GPIO_CFG_FLOATING);

    uart2_init();

    bt_profile = (initial_bt_profile <= (uint8_t)M87_BT_PRF_3) ? (bt_profile_t)initial_bt_profile : M87_BT_PRF_1;

    last_tx_time                  = 0;
    ch582f_state.sleeping         = true;
    ch582f_state.host_led_state   = 0;
    ch582f_state.battery_percent  = 100;
    ch582f_state.is_connected     = false;
    ch582f_state.is_pairing       = false;
    ch582f_state.low_battery      = false;
    ch582f_state.critical_battery = false;

    last_sw_mode  = get_hardware_switch_mode();
    sw_debouncing = false;
    ch582f_transport_mode(last_sw_mode);

    boot_sync_pending = true;
    boot_sync_timer   = timer_read();
}

static void ch582f_pairing_step_task(void) {
    if (pairing_step == 0u) {
        return;
    }
    if (conn_mode != M87_BT_MODE || ch582f_state.is_connected) {
        pairing_step = 0u;
        return;
    }

    static const uint16_t step_delays[] = {0u, 10u, 10u, 20u, 500u, 500u};
    if (timer_elapsed(pairing_step_timer) < step_delays[pairing_step]) {
        return;
    }

    ch582f_wake_if_needed();
    uint32_t now       = timer_read32();
    last_tx_time       = now;
    pairing_step_timer = (uint16_t)now;

    if (pairing_step == 1u) {
        uart2_write_buf_fast(name_pkt, sizeof(name_pkt));
        pairing_step = 2u;
    } else if (pairing_step == 2u) {
        ch582f_send_sys_cmd(ch582f_mode_ctrl_code(M87_BT_MODE));
        pairing_step = 3u;
    } else {
        ch582f_state.is_pairing           = true;
        ch582f_state.wireless_state_timer = now;
        uart2_write_buf_fast(pair_pkt, sizeof(pair_pkt));
        pairing_step = (pairing_step < 5u) ? (uint8_t)(pairing_step + 1u) : 0u;
    }
}

void ch582f_update(void) {
    connect_mode_t sw_mode = get_hardware_switch_mode();
    if (sw_mode != last_sw_mode) {
        last_sw_mode  = sw_mode;
        sw_debouncing = true;
        sw_timer      = timer_read();
    } else if (sw_debouncing && timer_elapsed(sw_timer) >= CH582F_SW_DEBOUNCE_MS) {
        sw_debouncing = false;
        if (sw_mode != conn_mode) {
            ch582f_transport_mode(sw_mode);
        }
    }

    host_driver_t *target_drv = (conn_mode == M87_WIRED_MODE) ? &chibios_driver : (host_driver_t *)&ch582f_host_driver;
    if (host_get_driver() != target_drv) {
        host_set_driver(target_drv);
    }

    if (ch582f_is_charging()) {
        ch582f_state.low_battery      = false;
        ch582f_state.critical_battery = false;
    }

    if (boot_sync_pending && timer_elapsed(boot_sync_timer) >= CH582F_BOOT_SYNC_MS) {
        boot_sync_pending = false;
        if (!ch582f_state.is_connected && !ch582f_state.is_pairing) {
            ch582f_wake_if_needed();
            ch582f_send_sys_cmd(ch582f_mode_ctrl_code(conn_mode));
            last_tx_time = timer_read32();
        }
    }

    if (bt_press.prf != 0u && !bt_press.triggered && timer_elapsed(bt_press_timer) >= BT_HOLD_TIMEOUT_MS) {
        bt_press.triggered = true;
        if (conn_mode == M87_BT_MODE) {
            ch582f_set_bt_profile((bt_profile_t)(bt_press.prf - 1u));
            ch582f_start_pairing();
        }
    }

    ch582f_pairing_step_task();

    if (ch582f_state.is_pairing && timer_elapsed32(ch582f_state.wireless_state_timer) >= CH582F_PAIRING_TIMEOUT_MS) {
        ch582f_state.is_pairing = false;
        pairing_step            = 0u;
    }

    uint8_t hdr;
    uint8_t param;
    bool    is_ack;
    while (uart2_poll_packet(&hdr, &param, &is_ack)) {
        ch582f_handle_rx_packet(hdr, param, is_ack);
    }
}

bool ch582f_process_record(uint16_t keycode, keyrecord_t *record) {
    if (!record->event.pressed && bt_press.prf != 0u) {
        if (KEYEQ(record->event.key, bt_press.pos)) {
            if (!bt_press.triggered && conn_mode == M87_BT_MODE) {
                ch582f_set_bt_profile((bt_profile_t)(bt_press.prf - 1u));
            }
            bt_press.prf = 0u;
            return false;
        }
    }

    if (keycode >= M87_BT1 && keycode <= M87_BT3) {
        if (record->event.pressed && conn_mode == M87_BT_MODE) {
            bt_press.pos       = record->event.key;
            bt_press.prf       = (uint8_t)(keycode - M87_BT1 + 1u);
            bt_press.triggered = false;
            bt_press_timer     = timer_read();
        }
        return false;
    }

    return true;
}

static void ch582f_set_bt_profile(const bt_profile_t profile) {
    if (profile == bt_profile && ch582f_state.is_connected && !ch582f_state.is_pairing) {
        return;
    }

    ch582f_reset_reports();
    pairing_step                      = 0u;
    bt_profile                        = profile;
    ch582f_state.is_pairing           = false;
    ch582f_state.is_connected         = false;
    ch582f_state.wireless_state_timer = timer_read32();

    m87_eeconfig_update_masked(profile, M87_EECFG_BT_PRF_MASK);

    if (conn_mode == M87_BT_MODE) {
        ch582f_wake_if_needed();
        ch582f_send_sys_cmd(ch582f_mode_ctrl_code(M87_BT_MODE));
        last_tx_time          = timer_read32();
        ch582f_state.sleeping = false;
    }
}

static void ch582f_start_pairing(void) {
    if (conn_mode != M87_BT_MODE) {
        return;
    }

    ch582f_reset_reports();
    boot_sync_pending = false;

    uint32_t now                      = timer_read32();
    ch582f_state.is_pairing           = true;
    ch582f_state.is_connected         = false;
    ch582f_state.wireless_state_timer = now;

    pairing_step       = 1u;
    pairing_step_timer = (uint16_t)now;
}

void ch582f_poll_battery(void) {
    ch582f_wake_if_needed();
    ch582f_send_sys_cmd(CH582F_CTRL_POLL_BATTERY);
    last_tx_time = timer_read32();
}

connect_mode_t ch582f_get_mode(void) {
    return conn_mode;
}

bt_profile_t ch582f_get_bt_profile(void) {
    return bt_profile;
}

bool ch582f_is_pairing(void) {
    return ch582f_state.is_pairing;
}

bool ch582f_is_connected(void) {
    return (conn_mode == M87_WIRED_MODE) ? true : ch582f_state.is_connected;
}

uint32_t ch582f_get_connected_time(void) {
    return ch582f_state.wireless_state_timer;
}

uint8_t ch582f_get_battery_level(void) {
    return ch582f_state.battery_percent;
}

bool ch582f_is_low_battery(void) {
    return ch582f_state.low_battery;
}

bool ch582f_is_charging(void) {
    return (SN_GPIO0->DATA & (1u << PIN_VBUS)) != 0;
}

bool ch582f_critical_sleep_due(void) {
    return ch582f_state.critical_battery &&
           !ch582f_is_charging() &&
           (conn_mode != M87_WIRED_MODE) &&
           (timer_elapsed32(critical_battery_timer) >= CH582F_CRITICAL_SLEEP_MS);
}

void ch582f_prepare_sleep(void) {
    if (conn_mode == M87_24G_MODE && ch582f_state.is_connected) {
        ch582f_wake_if_needed();
        ch582f_write_frame(CH582F_CMD_24G_NOTIFY, notify_24g_sleep, sizeof(notify_24g_sleep));
        last_tx_time = timer_read32();
    }
    uart2_wait_tx_idle();
    // Forces a wakeup command before the first report after MCU sleep (ST is frozen while asleep).
    ch582f_state.sleeping = true;
}

void ch582f_on_wakeup(void) {
    uart2_flush_rx();
    if (ch582f_state.critical_battery) {
        critical_battery_timer = timer_read32();
    }
    if (conn_mode != M87_WIRED_MODE) {
        ch582f_wake_if_needed();
        if (conn_mode == M87_24G_MODE && ch582f_state.is_connected) {
            ch582f_write_frame(CH582F_CMD_24G_NOTIFY, notify_24g_wake, sizeof(notify_24g_wake));
            last_tx_time = timer_read32();
        } else if (!ch582f_state.is_connected) {
            ch582f_state.wireless_state_timer = timer_read32();
        }
    }
}

static void ch582f_transport_mode(const connect_mode_t n_mode) {
    ch582f_reset_reports();
    bt_press.prf = 0u;
    pairing_step = 0u;
    ch582f_wake_if_needed();

    conn_mode                         = n_mode;
    ch582f_state.is_pairing           = false;
    ch582f_state.is_connected         = false;
    ch582f_state.sleeping             = false;
    ch582f_state.wireless_state_timer = timer_read32();
    last_tx_time                      = ch582f_state.wireless_state_timer;
    last_matrix_activity_trigger();

    host_set_driver((n_mode == M87_WIRED_MODE) ? &chibios_driver : (host_driver_t *)&ch582f_host_driver);
    ch582f_send_sys_cmd(ch582f_mode_ctrl_code(n_mode));
}

static void ch582f_handle_rx_packet(const uint8_t header, const uint8_t param, const bool is_ack) {
    if (is_ack) {
        ch582f_state.sleeping = false;
        return;
    }

    // Stock ROM 0x43F8..0x442C: these two are handled before the ACK path and never ACKed.
    if (header == CH582F_RX_HDR_STATUS) {
        if (param == CH582F_STATUS_IGNORED) {
            return;
        }
        if (param == CH582F_STATUS_AWAKE) {
            ch582f_state.sleeping = false;
            return;
        }
    }

    static const uint8_t ack_pkt[3] = {CH582F_RX_HDR_ACK, '\r', '\n'};
    uart2_write_buf_fast(ack_pkt, sizeof(ack_pkt));

    // Any frame proves the CH582F is awake, except DISCONNECTED (it sleeps right after).
    ch582f_state.sleeping = (header == CH582F_RX_HDR_STATUS && param == CH582F_STATUS_DISCONNECTED);

    if (header == CH582F_RX_HDR_STATUS) {
        switch (param) {
            case CH582F_STATUS_LOW_BATTERY:
                ch582f_state.low_battery = true;
                break;
            case CH582F_STATUS_BATTERY_CRITICAL:
                ch582f_state.low_battery = true;
                if (!ch582f_state.critical_battery) {
                    ch582f_state.critical_battery = true;
                    critical_battery_timer        = timer_read32();
                }
                break;
            case CH582F_STATUS_BATTERY_OK:
                ch582f_state.low_battery      = false;
                ch582f_state.critical_battery = false;
                break;
            case CH582F_STATUS_CONNECTED:
                if (!ch582f_state.is_connected) {
                    ch582f_state.is_connected         = true;
                    ch582f_state.wireless_state_timer = timer_read32();
                }
                ch582f_state.is_pairing = false;
                pairing_step            = 0u;
                break;
            case CH582F_STATUS_PAIRING:
                ch582f_state.is_pairing           = true;
                ch582f_state.is_connected         = false;
                ch582f_state.wireless_state_timer = timer_read32();
                break;
            case CH582F_STATUS_DISCONNECTED:
                if (ch582f_state.is_connected) {
                    ch582f_state.wireless_state_timer = timer_read32();
                }
                ch582f_state.is_connected = false;
                ch582f_state.is_pairing   = false;
                break;
            default:
                break;
        }
    } else if (header == CH582F_RX_HDR_LED) {
        if (param < 8u) {
            ch582f_state.host_led_state = param;
            if (!ch582f_state.is_connected) {
                ch582f_state.is_connected         = true;
                ch582f_state.wireless_state_timer = timer_read32();
            }
            ch582f_state.is_pairing = false;
            pairing_step            = 0u;
        }
    } else if (header == CH582F_RX_HDR_BATTERY) {
        ch582f_state.battery_percent = (param > 100u) ? 100u : param;
        if (ch582f_state.battery_percent > 20u) {
            ch582f_state.low_battery      = false;
            ch582f_state.critical_battery = false;
        }
    }
}

static uint8_t ch582f_driver_leds(void) {
    return ch582f_state.host_led_state;
}

static void ch582f_send_a1(report_keyboard_t *report) {
    report->reserved = 0x00;

    uint64_t cur_rep;
    __builtin_memcpy(&cur_rep, report, sizeof(cur_rep));
    if (cur_rep == last_keyboard_rep) {
        return;
    }
    last_keyboard_rep = cur_rep;

    ch582f_send_report(CH582F_CMD_KEYBOARD_REPORT, (const uint8_t *)report, sizeof(*report));
}

static void ch582f_send_keyboard(report_keyboard_t *report) {
    if (nkro_active) {
        nkro_active = false;
        memset(last_nkro_bits, 0, sizeof(last_nkro_bits));
        ch582f_send_report(CH582F_CMD_NKRO_REPORT, last_nkro_bits, sizeof(last_nkro_bits));
    }
    ch582f_send_a1(report);
}

// Stock layout: 0xA1 carries mods (here also up to 6 usages >= 0x70 that 0xA2 cannot hold),
// 0xA2 carries report->bits[0..13] 1:1 (usages 0x00..0x6F).
static void ch582f_driver_send_nkro(report_nkro_t *report) {
    report_keyboard_t k_report = {.mods = report->mods};
    uint8_t           count    = 0;
    for (uint8_t byte_i = CH582F_NKRO_BYTES; byte_i < NKRO_REPORT_BITS && count < KEYBOARD_REPORT_KEYS; byte_i++) {
        uint8_t bits = report->bits[byte_i];
        for (uint8_t bit = 0; bits != 0u && count < KEYBOARD_REPORT_KEYS; bit++, bits >>= 1) {
            if (bits & 1u) {
                k_report.keys[count++] = (uint8_t)((byte_i << 3) | bit);
            }
        }
    }
    ch582f_send_a1(&k_report);

    if (memcmp(last_nkro_bits, report->bits, CH582F_NKRO_BYTES) != 0) {
        memcpy(last_nkro_bits, report->bits, CH582F_NKRO_BYTES);
        bool any = false;
        for (uint8_t i = 0u; i < CH582F_NKRO_BYTES; i++) {
            if (last_nkro_bits[i] != 0u) {
                any = true;
                break;
            }
        }
        nkro_active = any;
        ch582f_send_report(CH582F_CMD_NKRO_REPORT, report->bits, CH582F_NKRO_BYTES);
    }
}

static void ch582f_driver_send_mouse(report_mouse_t *report) {
    (void)report;
}

static void ch582f_driver_send_extra(report_extra_t *report) {
    if (report->report_id == REPORT_ID_CONSUMER) {
        uint8_t data[2] = {(uint8_t)report->usage, (uint8_t)(report->usage >> 8)};
        ch582f_send_report(CH582F_CMD_CONSUMER_REPORT, data, sizeof(data));
    } else if (report->report_id == REPORT_ID_SYSTEM) {
        // 0x81 power down -> bit0, 0x82 sleep -> bit1, 0x83 wake up -> bit2, release -> 0
        uint16_t usage = report->usage;
        uint8_t  mask  = (usage >= SYSTEM_POWER_DOWN && usage <= SYSTEM_WAKE_UP) ? (uint8_t)(1u << (usage - SYSTEM_POWER_DOWN)) : 0;
        ch582f_send_report(CH582F_CMD_SYSTEM_REPORT, &mask, 1u);
    }
}

static void ch582f_driver_send_raw_hid(uint8_t *data, uint8_t length) {
    if (chibios_driver.send_raw_hid) {
        chibios_driver.send_raw_hid(data, length);
    }
}

static void ch582f_wake_if_needed(void) {
    // Stock ROM 0x41D2..0x4204 wakes unconditionally before any 0xA6/HID TX; HID callers guard wired mode.
    if (ch582f_state.sleeping || (last_tx_time != 0u && timer_elapsed32(last_tx_time) >= 2000u)) {
        ch582f_send_sys_cmd(CH582F_CTRL_WAKEUP);
        wait_ms(4);
        ch582f_state.sleeping = false;
        last_tx_time          = timer_read32();
    }
}

static connect_mode_t get_hardware_switch_mode(void) {
    uint32_t p0 = SN_GPIO0->DATA;

    if (!(p0 & (1u << PIN_SWITCH_BT))) {
        return M87_BT_MODE;
    }
    if (!(p0 & (1u << PIN_SWITCH_24G))) {
        return M87_24G_MODE;
    }
    return M87_WIRED_MODE;
}
