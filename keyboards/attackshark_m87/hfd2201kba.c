// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#include <hal.h>
#include "quantum.h"
#include "ch582f.h"
#include "hfd2201kba.h"
#include "hfd_anim.h"
#include "m87_sleep.h"
#include "m87_socd.h"
#include "usb_main.h"
#include "usb_util.h"
#if defined(VIA_ENABLE)
#    include "via.h"
#endif

#define M87_USB_REMOTE_WAKEUP_ENABLED (2u)

static bool    last_usb_active = false;
static bool    last_usb_susp   = false;
static uint8_t last_led_bits   = 0xFF;

static void update_hardware_indicators(bool blank) {
    bool    hide_leds = blank || (ch582f_get_mode() != M87_WIRED_MODE && !ch582f_is_charging() && ch582f_is_low_battery());
    uint8_t cur_leds  = hide_leds ? 0u : ((host_keyboard_led_state().caps_lock ? 1u : 0u) | (keymap_config.no_gui ? 2u : 0u));
    if (cur_leds != last_led_bits) {
        last_led_bits = cur_leds;
        if (cur_leds & 1) {
            SN_GPIO0->BSET = (1u << PIN_LED_CAPS);
        } else {
            SN_GPIO0->BCLR = (1u << PIN_LED_CAPS);
        }

        if (cur_leds & 2) {
            SN_GPIO0->BSET = (1u << PIN_LED_WINLOCK);
        } else {
            SN_GPIO0->BCLR = (1u << PIN_LED_WINLOCK);
        }
    }
}

void m87_refresh_hardware_indicators(void) {
    last_led_bits = 0xFF;
    update_hardware_indicators(last_usb_susp);
}

bool m87_eeconfig_update_masked(const uint32_t value, const uint32_t mask) {
    if (!eeconfig_is_enabled()) {
        return false;
    }

    uint32_t old_cfg = eeconfig_read_kb();
    uint32_t cfg     = (old_cfg & ~mask) | (value & mask);
    if (cfg != old_cfg) {
        eeconfig_update_kb(cfg);
    }
    return true;
}

uint8_t m87_load_settings(void) {
    if (!eeconfig_is_enabled()) {
        return 0;
    }

    uint32_t cfg   = eeconfig_read_kb();
    uint8_t  zones = M87_ZONE_ALL;
    if (cfg & M87_EECFG_SIDELIGHT_OFF) zones &= (uint8_t)~M87_ZONE_SIDELIGHT;
    if (cfg & M87_EECFG_LIGHTBAR_OFF)  zones &= (uint8_t)~M87_ZONE_LIGHTBAR;
    if (cfg & M87_EECFG_KEYLIGHT_OFF)  zones &= (uint8_t)~M87_ZONE_KEYLIGHT;
    m87_set_user_zone_mask(zones);

    m87_set_wireless_eco(!(cfg & M87_EECFG_WIRELESS_ECO_OFF));
    m87_set_wireless_eco_mins((uint8_t)((cfg >> M87_EECFG_ECO_MIN_SHIFT) & 0xFFu));

#if defined(AUTO_SHIFT_ENABLE)
    if (cfg & M87_EECFG_AUTOSHIFT_ON) {
        autoshift_enable();
    } else {
        autoshift_disable();
    }
    uint8_t as_timeout = (uint8_t)((cfg >> M87_EECFG_AS_TIME_SHIFT) & 0xFFu);
    set_autoshift_timeout((as_timeout >= 80) ? as_timeout : AUTO_SHIFT_TIMEOUT);
#endif

    uint8_t socd_groups = M87_SOCD_GROUP_DEFAULT;
    if (cfg & M87_EECFG_SOCD_AD_OFF) socd_groups &= (uint8_t)~M87_SOCD_GROUP_AD;
    if (cfg & M87_EECFG_SOCD_WS_OFF) socd_groups &= (uint8_t)~M87_SOCD_GROUP_WS;
    if (cfg & M87_EECFG_SOCD_LR_ON)  socd_groups |= M87_SOCD_GROUP_LR;
    if (cfg & M87_EECFG_SOCD_UD_ON)  socd_groups |= M87_SOCD_GROUP_UD;
    m87_socd_set_groups(socd_groups);
    m87_socd_set_mode((cfg & M87_EECFG_SOCD_NEUTRAL) ? M87_SOCD_MODE_NEUTRAL : M87_SOCD_MODE_LAST_INPUT);
    m87_socd_set_enabled((cfg & M87_EECFG_SOCD_ON) != 0u);
    m87_set_feedback_mode((m87_feedback_mode_t)((cfg >> M87_EECFG_FEEDBACK_SHIFT) & 0x03u));

    return (uint8_t)(cfg & M87_EECFG_BT_PRF_MASK);
}

void eeconfig_init_kb(void) {
    eeconfig_update_kb(0);
    m87_set_user_zone_mask(M87_ZONE_ALL);
    m87_set_wireless_eco(true);
    m87_set_wireless_eco_mins(M87_WIRELESS_ECO_DEFAULT_MINS);
#if defined(AUTO_SHIFT_ENABLE)
    autoshift_disable();
    set_autoshift_timeout(AUTO_SHIFT_TIMEOUT);
#endif
    m87_socd_set_enabled(false);
    m87_socd_set_mode(M87_SOCD_MODE_LAST_INPUT);
    m87_socd_set_groups(M87_SOCD_GROUP_DEFAULT);
    m87_set_feedback_mode(M87_FEEDBACK_BLINK);
    eeconfig_init_user();
}

void m87_save_settings(void) {
    uint8_t  zones       = m87_get_user_zone_mask();
    uint8_t  socd_groups = m87_socd_get_groups();
    uint32_t cfg         = 0;

    if (!(zones & M87_ZONE_SIDELIGHT)) cfg |= M87_EECFG_SIDELIGHT_OFF;
    if (!(zones & M87_ZONE_LIGHTBAR))  cfg |= M87_EECFG_LIGHTBAR_OFF;
    if (!(zones & M87_ZONE_KEYLIGHT))  cfg |= M87_EECFG_KEYLIGHT_OFF;
    if (!m87_get_wireless_eco())       cfg |= M87_EECFG_WIRELESS_ECO_OFF;
    cfg |= ((uint32_t)m87_get_wireless_eco_mins() << M87_EECFG_ECO_MIN_SHIFT);

#if defined(AUTO_SHIFT_ENABLE)
    if (get_autoshift_state()) {
        cfg |= M87_EECFG_AUTOSHIFT_ON;
    }
    uint16_t as_t    = get_generic_autoshift_timeout();
    uint8_t  as_byte = (as_t < 80) ? 80 : ((as_t > 255) ? 255 : (uint8_t)as_t);
    cfg |= ((uint32_t)as_byte << M87_EECFG_AS_TIME_SHIFT);
#endif

    if (m87_socd_get_enabled())                               cfg |= M87_EECFG_SOCD_ON;
    if (m87_socd_get_mode() == M87_SOCD_MODE_NEUTRAL)         cfg |= M87_EECFG_SOCD_NEUTRAL;
    if (!(socd_groups & M87_SOCD_GROUP_AD))                   cfg |= M87_EECFG_SOCD_AD_OFF;
    if (!(socd_groups & M87_SOCD_GROUP_WS))                   cfg |= M87_EECFG_SOCD_WS_OFF;
    if (socd_groups & M87_SOCD_GROUP_LR)                      cfg |= M87_EECFG_SOCD_LR_ON;
    if (socd_groups & M87_SOCD_GROUP_UD)                      cfg |= M87_EECFG_SOCD_UD_ON;
    cfg |= (((uint32_t)m87_get_feedback_mode() & 0x03u) << M87_EECFG_FEEDBACK_SHIFT);

    const uint32_t mask = M87_EECFG_SIDELIGHT_OFF | M87_EECFG_LIGHTBAR_OFF | M87_EECFG_KEYLIGHT_OFF |
                          M87_EECFG_WIRELESS_ECO_OFF | M87_EECFG_ECO_MIN_MASK |
                          M87_EECFG_AUTOSHIFT_ON | M87_EECFG_AS_TIME_MASK |
                          M87_EECFG_SOCD_ON | M87_EECFG_SOCD_NEUTRAL |
                          M87_EECFG_SOCD_AD_OFF | M87_EECFG_SOCD_WS_OFF |
                          M87_EECFG_SOCD_LR_ON | M87_EECFG_SOCD_UD_ON |
                          M87_EECFG_FEEDBACK_MASK;
    m87_eeconfig_update_masked(cfg, mask);
}

void keyboard_post_init_kb(void) {
    last_usb_active = usb_connected_state();

    SN_GPIO0->BCLR  = (1u << PIN_LED_CAPS) | (1u << PIN_LED_WINLOCK);
    SN_GPIO0->MODE |= (1u << PIN_LED_CAPS) | (1u << PIN_LED_WINLOCK);
    SN_GPIO0->CFG  &= ~(CFG_MASK(PIN_LED_CAPS) | CFG_MASK(PIN_LED_WINLOCK));

    uint8_t bt_prf = m87_load_settings();
    ch582f_init(bt_prf);
    hfd_anim_init();
    update_hardware_indicators(false);

    keyboard_post_init_user();
}

void housekeeping_task_kb(void) {
    ch582f_update();

    bool usb_susp = (ch582f_get_mode() == M87_WIRED_MODE && USB_DRIVER.state == USB_SUSPENDED);
    if (usb_susp != last_usb_susp) {
        last_usb_susp = usb_susp;
        m87_set_usb_suspended(usb_susp);
        if (usb_susp) {
            m87_socd_clear_state();
        }
    }
    if (usb_susp && (USB_DRIVER.status & M87_USB_REMOTE_WAKEUP_ENABLED) && m87_any_key_pressed()) {
        usbWakeupHost(&USB_DRIVER);
    }
    update_hardware_indicators(usb_susp);

    bool cur_usb_active = usb_connected_state();
    if (cur_usb_active != last_usb_active) {
        last_usb_active = cur_usb_active;
        if (cur_usb_active && !power_on_wave_is_active()) {
            power_on_wave_start();
        }
    }

    hfd_anim_task();
    m87_sleep_task();

    housekeeping_task_user();
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    if (!process_record_user(keycode, record) || !ch582f_process_record(keycode, record) ||
        !hfd_anim_process_record(keycode, record)) {
        return false;
    }

    return m87_socd_process_record(keycode, record);
}

#if defined(VIA_ENABLE)
enum {
    M87_VIA_KEYLIGHT = 1,
    M87_VIA_SIDELIGHT,
    M87_VIA_LIGHTBAR,
    M87_VIA_WIRELESS_ECO,
    M87_VIA_AUTOSHIFT_ENABLE,
    M87_VIA_AUTOSHIFT_TIMEOUT,
    M87_VIA_WIRELESS_TIMEOUT,
    M87_VIA_SOCD_ENABLE,
    M87_VIA_SOCD_MODE,
    M87_VIA_SOCD_PAIR_AD,
    M87_VIA_SOCD_PAIR_WS,
    M87_VIA_SOCD_PAIR_LR,
    M87_VIA_SOCD_PAIR_UD,
    M87_VIA_FEEDBACK_MODE = 14
};

static inline void set_zone_bit(uint8_t bit, bool enable) {
    uint8_t zones = m87_get_user_zone_mask();
    if (enable) {
        zones |= bit;
    } else {
        zones &= (uint8_t)~bit;
    }
    m87_set_user_zone_mask(zones);
}

static inline void set_socd_group_bit(uint8_t bit, bool enable) {
    uint8_t groups = m87_socd_get_groups();
    if (enable) {
        groups |= bit;
    } else {
        groups &= (uint8_t)~bit;
    }
    m87_socd_set_groups(groups);
}

void via_custom_value_command_kb(uint8_t *data, uint8_t length) {
    (void)length;
    uint8_t *command_id = &(data[0]);
    uint8_t  channel_id = data[1];
    uint8_t  value_id   = data[2];
    uint8_t *value_data = &(data[3]);

    if (channel_id != id_custom_channel) {
        *command_id = id_unhandled;
        return;
    }

    switch (*command_id) {
        case id_custom_get_value: {
            uint8_t zones       = m87_get_user_zone_mask();
            uint8_t socd_groups = m87_socd_get_groups();
            switch (value_id) {
                case M87_VIA_KEYLIGHT:         value_data[0] = (zones & M87_ZONE_KEYLIGHT) ? 1 : 0; break;
                case M87_VIA_SIDELIGHT:        value_data[0] = (zones & M87_ZONE_SIDELIGHT) ? 1 : 0; break;
                case M87_VIA_LIGHTBAR:         value_data[0] = (zones & M87_ZONE_LIGHTBAR) ? 1 : 0; break;
                case M87_VIA_WIRELESS_ECO:     value_data[0] = m87_get_wireless_eco() ? 1 : 0; break;
#    if defined(AUTO_SHIFT_ENABLE)
                case M87_VIA_AUTOSHIFT_ENABLE: value_data[0] = get_autoshift_state() ? 1 : 0; break;
                case M87_VIA_AUTOSHIFT_TIMEOUT: {
                    uint16_t t = get_generic_autoshift_timeout();
                    value_data[0] = (t > 255) ? 255 : (uint8_t)t;
                    break;
                }
#    endif
                case M87_VIA_WIRELESS_TIMEOUT: value_data[0] = m87_get_wireless_eco_mins(); break;
                case M87_VIA_SOCD_ENABLE:      value_data[0] = m87_socd_get_enabled() ? 1 : 0; break;
                case M87_VIA_SOCD_MODE:        value_data[0] = (uint8_t)m87_socd_get_mode(); break;
                case M87_VIA_SOCD_PAIR_AD:     value_data[0] = (socd_groups & M87_SOCD_GROUP_AD) ? 1 : 0; break;
                case M87_VIA_SOCD_PAIR_WS:     value_data[0] = (socd_groups & M87_SOCD_GROUP_WS) ? 1 : 0; break;
                case M87_VIA_SOCD_PAIR_LR:     value_data[0] = (socd_groups & M87_SOCD_GROUP_LR) ? 1 : 0; break;
                case M87_VIA_SOCD_PAIR_UD:     value_data[0] = (socd_groups & M87_SOCD_GROUP_UD) ? 1 : 0; break;
                case M87_VIA_FEEDBACK_MODE:    value_data[0] = (uint8_t)m87_get_feedback_mode(); break;
                default:
                    *command_id = id_unhandled;
                    break;
            }
            break;
        }

        case id_custom_set_value:
            switch (value_id) {
                case M87_VIA_KEYLIGHT:         set_zone_bit(M87_ZONE_KEYLIGHT, value_data[0] != 0); break;
                case M87_VIA_SIDELIGHT:        set_zone_bit(M87_ZONE_SIDELIGHT, value_data[0] != 0); break;
                case M87_VIA_LIGHTBAR:         set_zone_bit(M87_ZONE_LIGHTBAR, value_data[0] != 0); break;
                case M87_VIA_WIRELESS_ECO:     m87_set_wireless_eco(value_data[0] != 0); break;
#    if defined(AUTO_SHIFT_ENABLE)
                case M87_VIA_AUTOSHIFT_ENABLE:
                    if (value_data[0]) {
                        autoshift_enable();
                    } else {
                        autoshift_disable();
                    }
                    break;
                case M87_VIA_AUTOSHIFT_TIMEOUT:
                    set_autoshift_timeout((value_data[0] < 80) ? 80 : value_data[0]);
                    break;
#    endif
                case M87_VIA_WIRELESS_TIMEOUT:
                    m87_set_wireless_eco_mins(value_data[0]);
                    break;
                case M87_VIA_SOCD_ENABLE:
                    m87_socd_set_enabled(value_data[0] != 0);
                    break;
                case M87_VIA_SOCD_MODE:
                    m87_socd_set_mode((m87_socd_mode_t)value_data[0]);
                    break;
                case M87_VIA_SOCD_PAIR_AD:
                    set_socd_group_bit(M87_SOCD_GROUP_AD, value_data[0] != 0);
                    break;
                case M87_VIA_SOCD_PAIR_WS:
                    set_socd_group_bit(M87_SOCD_GROUP_WS, value_data[0] != 0);
                    break;
                case M87_VIA_SOCD_PAIR_LR:
                    set_socd_group_bit(M87_SOCD_GROUP_LR, value_data[0] != 0);
                    break;
                case M87_VIA_SOCD_PAIR_UD:
                    set_socd_group_bit(M87_SOCD_GROUP_UD, value_data[0] != 0);
                    break;
                case M87_VIA_FEEDBACK_MODE:
                    m87_set_feedback_mode((m87_feedback_mode_t)value_data[0]);
                    break;
                default:
                    *command_id = id_unhandled;
                    break;
            }
            break;

        case id_custom_save:
            m87_save_settings();
            break;

        default:
            *command_id = id_unhandled;
            break;
    }
}
#endif
