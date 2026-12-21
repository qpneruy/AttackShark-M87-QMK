// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "quantum.h"
#include <lib/lib8tion/lib8tion.h>
#include "hfd_anim.h"
#include "hfd2201kba.h"
#include "ch582f.h"
#include "m87_socd.h"
#if defined(ATTACKSHARK_M87_STRIP_MIRROR)
#    include "sn32f2xx.h"
#endif

// ==========================================================================
// 0. FEATURE FLAGS NORMALIZATION
// ==========================================================================

#if !defined(M87_CUSTOM_ANIMATIONS_ENABLE) || !defined(RGB_MATRIX_ENABLE)
#    undef M87_WAVE_F8_ENABLE
#    undef M87_RGB_INERTIA_ENABLE
#endif

// ==========================================================================
// 1. CONSTANTS & LOOKUP TABLES
// ==========================================================================

#define M87_IDLE_TIMEOUT_MS          600000u
#define RGB_MODE_COOLDOWN_MS         260
#define BATTERY_SHOW_DURATION_MS     3000u
#define BATTERY_POLL_INTERVAL_MS     300000u

#define FEEDBACK_BLINK_HALF_MS       120u
#define FEEDBACK_BLINK_ON_HALVES     4u
#define FEEDBACK_BLINK_OFF_HALVES    6u

#define FB_FLAG_AUTOSHIFT            (1u << 0)
#define FB_FLAG_SOCD                 (1u << 1)
#define FB_FLAG_WINLOCK              (1u << 2)

typedef enum {
    FB_TARGET_NONE = 0,
    FB_TARGET_AUTOSHIFT,
    FB_TARGET_SOCD,
    FB_TARGET_WINLOCK,
    FB_TARGET_LAYER
} fb_target_t;

extern void last_matrix_activity_trigger(void);

#if defined(M87_WAVE_F8_ENABLE)
#    define WAVE_DURATION_FLASH   256
#    define WAVE_DURATION_SPREAD  768
#    define WAVE_DURATION_TOTAL   (WAVE_DURATION_FLASH + WAVE_DURATION_SPREAD)
#endif

#if defined(M87_RGB_INERTIA_ENABLE)
#    define RGB_ADJ_COOLDOWN_MS   110
#    define RGB_INERTIA_TICK_MS   10
#endif

// ==========================================================================
// 2. STATE VARIABLES
// ==========================================================================

volatile uint8_t      m87_led_zone_mask       = M87_ZONE_ALL;
static uint8_t        m87_user_zone_mask      = M87_ZONE_ALL;
static bool           rgb_user_off            = false;
static bool           usb_suspended           = false;
static uint8_t        last_rgb_mode           = 0;
static bool           battery_show_active     = false;
static uint32_t       battery_show_start      = 0;
static bool           was_charging            = false;
static bool           was_connected           = false;
static uint32_t       last_batt_poll_time     = 0;
static uint32_t       rgb_mode_cooldown_timer = 0;

static m87_feedback_mode_t m87_feedback_mode  = M87_FEEDBACK_BLINK;
#if defined(RGB_MATRIX_ENABLE)
static uint8_t        fb_prev_flags           = 0u;
static uint8_t        fb_prev_layer           = 0u;
static struct {
    uint32_t start_time;
    uint8_t  target;
    uint8_t  param;
    uint8_t  r;
    uint8_t  g;
    uint8_t  b;
    uint8_t  half_cycles;
    bool     active;
} fb_blink;
#endif

#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_KEYREACTIVE_ENABLED)
static uint8_t        reactive_delta          = 0;
static uint8_t        reactive_ring_idx       = 0;
static uint8_t        reactive_ring_led[LED_HITS_TO_REMEMBER];
static uint8_t        reactive_ring_delta[LED_HITS_TO_REMEMBER];
#endif

#if defined(M87_WAVE_F8_ENABLE)
static uint32_t       wave_start_time         = 0;
static bool           wave_active             = false;
static bool           allow_curtain_reveal    = true;
#endif

#if defined(M87_RGB_INERTIA_ENABLE)
static uint32_t       rgb_adj_cooldown_timer  = 0;
static uint8_t        rgb_target_hue          = 0;
static uint8_t        rgb_target_val          = 0;
static uint8_t        rgb_target_spd          = 0;
static deferred_token rgb_inertia_token       = INVALID_DEFERRED_TOKEN;
#endif

// ==========================================================================
// 3. PRIVATE PROTOTYPES
// ==========================================================================

#if defined(M87_WAVE_F8_ENABLE)
static bool     expand_effect_render(uint8_t led_min, uint8_t led_max, uint32_t now, bool is_overlay);
#endif

#if defined(M87_RGB_INERTIA_ENABLE)
static void     rgb_inertia_sync(void);
static void     rgb_inertia_flush(void);
static void     rgb_inertia_step(uint8_t *cfg_val, uint8_t *target_val, void (*step_fn)(void));
static uint8_t  step_toward_u8(uint8_t cur, uint8_t target, uint8_t step);
#endif

#if defined(RGB_MATRIX_ENABLE)
#    if defined(ATTACKSHARK_M87_STRIP_MIRROR)
static void     render_battery_indicator(void);
#    endif
static void     render_battery_warn(uint8_t led_min, uint8_t led_max, uint32_t now, bool critical, bool low_batt);
static void     render_wireless_indicator(uint8_t led_min, uint8_t led_max, uint32_t now, bool low_batt);
static uint8_t  feedback_read_flags(void);
static uint8_t  feedback_get_custom_layer(void);
static void     feedback_poll_toggles(void);
static void     render_toggle_feedback(uint8_t led_min, uint8_t led_max, uint32_t now);
#endif

// ==========================================================================
// DEFERRED EXECUTION CALLBACKS
// ==========================================================================

#if defined(M87_RGB_INERTIA_ENABLE)
static uint32_t rgb_inertia_callback(uint32_t trigger_time, void *cb_arg) {
    (void)trigger_time;
    (void)cb_arg;

    int8_t hue_diff = (int8_t)(rgb_target_hue - rgb_matrix_config.hsv.h);
    if (hue_diff > 0) {
        rgb_matrix_config.hsv.h += (hue_diff > 2) ? 2 : 1;
    } else if (hue_diff < 0) {
        rgb_matrix_config.hsv.h -= (hue_diff < -2) ? 2 : 1;
    }

    rgb_matrix_config.hsv.v = step_toward_u8(rgb_matrix_config.hsv.v, rgb_target_val, 2);
    rgb_matrix_config.speed = step_toward_u8(rgb_matrix_config.speed, rgb_target_spd, 2);

    if (rgb_matrix_config.hsv.h == rgb_target_hue &&
        rgb_matrix_config.hsv.v == rgb_target_val &&
        rgb_matrix_config.speed == rgb_target_spd) {
        rgb_inertia_token = INVALID_DEFERRED_TOKEN;
        return 0;
    }

    return RGB_INERTIA_TICK_MS;
}
#endif

// ==========================================================================
// 4. PUBLIC API & LIFECYCLE HOOKS
// ==========================================================================

static void m87_sync_led_zones(void) {
    bool idle_blank   = (last_input_activity_elapsed() >= M87_IDLE_TIMEOUT_MS);
    m87_led_zone_mask = (usb_suspended || rgb_user_off || idle_blank) ? 0u : m87_user_zone_mask;
}

uint8_t m87_get_user_zone_mask(void) {
    return m87_user_zone_mask;
}

void m87_set_user_zone_mask(uint8_t mask) {
    m87_user_zone_mask = mask & M87_ZONE_ALL;
    m87_sync_led_zones();
}

m87_feedback_mode_t m87_get_feedback_mode(void) {
    return m87_feedback_mode;
}

void m87_set_feedback_mode(m87_feedback_mode_t mode) {
    m87_feedback_mode = (mode <= M87_FEEDBACK_OFF) ? mode : M87_FEEDBACK_BLINK;
#if defined(RGB_MATRIX_ENABLE)
    if (m87_feedback_mode != M87_FEEDBACK_BLINK && m87_feedback_mode != M87_FEEDBACK_BOTH) {
        fb_blink.active = false;
    }
#endif
}

void m87_set_usb_suspended(bool suspended) {
    usb_suspended = suspended;
    m87_sync_led_zones();
}

void hfd_anim_init(void) {
    was_charging        = ch582f_is_charging();
    was_connected       = ch582f_is_connected();
    last_batt_poll_time = timer_read32();
#if defined(RGB_MATRIX_ENABLE)
    if (!rgb_matrix_is_enabled()) {
        rgb_user_off = true;
        rgb_matrix_enable_noeeprom();
    }
    last_rgb_mode   = rgb_matrix_config.mode;
    fb_prev_flags   = feedback_read_flags();
    fb_prev_layer   = feedback_get_custom_layer();
    fb_blink.active = false;
#endif
    m87_sync_led_zones();
#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_KEYREACTIVE_ENABLED)
    hfd_anim_reset_reactive_prism();
#endif
#if defined(M87_RGB_INERTIA_ENABLE)
    rgb_inertia_sync();
#endif
#if defined(M87_WAVE_F8_ENABLE)
    power_on_wave_start();
#endif
}

void hfd_anim_task(void) {
    if (battery_show_active && timer_elapsed32(battery_show_start) >= BATTERY_SHOW_DURATION_MS) {
        battery_show_active = false;
    }

#if defined(RGB_MATRIX_ENABLE)
    // Keep rgb_matrix enabled so status/battery indicators always render even when VIA selects Effect 0
    if (!rgb_matrix_is_enabled()) {
        rgb_matrix_enable_noeeprom();
        rgb_user_off = true;
    } else if (rgb_matrix_config.mode != last_rgb_mode) {
        last_rgb_mode = rgb_matrix_config.mode;
        rgb_user_off  = false;
    }
    feedback_poll_toggles();
#endif
    m87_sync_led_zones();

    bool is_charging  = ch582f_is_charging();
    bool is_connected = ch582f_is_connected();
    if (ch582f_get_mode() != M87_WIRED_MODE) {
        if (was_charging && !is_charging) {
            last_matrix_activity_trigger();
            ch582f_poll_battery();
            last_batt_poll_time = timer_read32();
        } else if (!was_connected && is_connected) {
            ch582f_poll_battery();
            last_batt_poll_time = timer_read32();
        } else if (is_connected && last_input_activity_elapsed() < 1000u &&
                   timer_elapsed32(last_batt_poll_time) >= BATTERY_POLL_INTERVAL_MS) {
            ch582f_poll_battery();
            last_batt_poll_time = timer_read32();
        }
    }
    was_charging  = is_charging;
    was_connected = is_connected;

#if defined(M87_WAVE_F8_ENABLE)
    if (wave_active && timer_elapsed32(wave_start_time) >= WAVE_DURATION_TOTAL) {
        allow_curtain_reveal = false;
        wave_active          = false;
    }
#endif
}

bool hfd_anim_process_record(uint16_t keycode, keyrecord_t *record) {
    switch (keycode) {
        case BATTERY_LEVEL:
        case M87_RGB_SAVE:
        case SIDELIGHT_TOGG:
        case LIGHTBAR_TOGG:
        case KEYLIGHT_TOGG:
#if defined(RGB_MATRIX_ENABLE)
        case RM_NEXT:
        case RM_PREV:
        case RM_TOGG:
        case RM_HUEU:
        case RM_HUED:
        case RM_VALU:
        case RM_VALD:
        case RM_SPDU:
        case RM_SPDD:
#endif
            if (!record->event.pressed) {
                return false;
            }
            break;
        default:
#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_KEYREACTIVE_ENABLED)
            if (record->event.pressed && rgb_matrix_config.mode == RGB_MATRIX_CUSTOM_REACTIVE_PRISM) {
                uint8_t led = g_led_config.matrix_co[record->event.key.row][record->event.key.col];
                if (led < RGB_MATRIX_LED_COUNT) {
                    reactive_delta                        += 2u;
                    reactive_ring_led[reactive_ring_idx]   = led;
                    reactive_ring_delta[reactive_ring_idx] = reactive_delta;
                    if (++reactive_ring_idx >= LED_HITS_TO_REMEMBER) {
                        reactive_ring_idx = 0;
                    }
                }
            }
#endif
            return true;
    }

    bool can_mode_step = (timer_elapsed32(rgb_mode_cooldown_timer) >= RGB_MODE_COOLDOWN_MS);

    switch (keycode) {
        case BATTERY_LEVEL:
            ch582f_poll_battery();
            last_batt_poll_time = timer_read32();
            battery_show_active = true;
            battery_show_start  = last_batt_poll_time;
            return false;

        case M87_RGB_SAVE:
            hfd_anim_flush_before_save();
#if defined(RGB_MATRIX_ENABLE)
            eeconfig_force_flush_rgb_matrix();
#endif
            m87_save_settings();
            return false;

        case SIDELIGHT_TOGG:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                m87_user_zone_mask     ^= M87_ZONE_SIDELIGHT;
                rgb_user_off            = false;
                m87_sync_led_zones();
            }
            return false;

        case LIGHTBAR_TOGG:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                m87_user_zone_mask     ^= M87_ZONE_LIGHTBAR;
                rgb_user_off            = false;
                m87_sync_led_zones();
            }
            return false;

        case KEYLIGHT_TOGG:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                m87_user_zone_mask     ^= M87_ZONE_KEYLIGHT;
                rgb_user_off            = false;
                m87_sync_led_zones();
            }
            return false;

#if defined(RGB_MATRIX_ENABLE)
        case RM_NEXT:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                rgb_user_off            = false;
                rgb_matrix_step_noeeprom();
                last_rgb_mode = rgb_matrix_config.mode;
                m87_sync_led_zones();
            }
            return false;

        case RM_PREV:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                rgb_user_off            = false;
                rgb_matrix_step_reverse_noeeprom();
                last_rgb_mode = rgb_matrix_config.mode;
                m87_sync_led_zones();
            }
            return false;

        case RM_TOGG:
            if (can_mode_step) {
                rgb_mode_cooldown_timer = timer_read32();
                rgb_user_off            = !rgb_user_off;
                m87_sync_led_zones();
#    if defined(M87_RGB_INERTIA_ENABLE)
                rgb_inertia_sync();
#    endif
            }
            return false;

        case RM_HUEU:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.hsv.h, &rgb_target_hue, rgb_matrix_increase_hue_noeeprom);
#    else
            rgb_matrix_increase_hue_noeeprom();
#    endif
            return false;

        case RM_HUED:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.hsv.h, &rgb_target_hue, rgb_matrix_decrease_hue_noeeprom);
#    else
            rgb_matrix_decrease_hue_noeeprom();
#    endif
            return false;

        case RM_VALU:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.hsv.v, &rgb_target_val, rgb_matrix_increase_val_noeeprom);
#    else
            rgb_matrix_increase_val_noeeprom();
#    endif
            return false;

        case RM_VALD:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.hsv.v, &rgb_target_val, rgb_matrix_decrease_val_noeeprom);
#    else
            rgb_matrix_decrease_val_noeeprom();
#    endif
            return false;

        case RM_SPDU:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.speed, &rgb_target_spd, rgb_matrix_increase_speed_noeeprom);
#    else
            rgb_matrix_increase_speed_noeeprom();
#    endif
            return false;

        case RM_SPDD:
#    if defined(M87_RGB_INERTIA_ENABLE)
            rgb_inertia_step(&rgb_matrix_config.speed, &rgb_target_spd, rgb_matrix_decrease_speed_noeeprom);
#    else
            rgb_matrix_decrease_speed_noeeprom();
#    endif
            return false;
#endif
        default:
            return true;
    }
}

#if defined(RGB_MATRIX_ENABLE)
bool rgb_matrix_indicators_advanced_kb(uint8_t led_min, uint8_t led_max) {
    if (!rgb_matrix_indicators_advanced_user(led_min, led_max)) {
        return false;
    }

    if (usb_suspended) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
        return true;
    }

    uint32_t now = timer_read32();
    if (battery_show_active && (now - battery_show_start) >= BATTERY_SHOW_DURATION_MS) {
        battery_show_active = false;
    }

    bool    unplugged_wireless = (ch582f_get_mode() != M87_WIRED_MODE) && !ch582f_is_charging();
    uint8_t batt_pct           = ch582f_get_battery_level();
    bool    low_batt           = unplugged_wireless && ch582f_is_low_battery();
    bool    anim_running       = hfd_anim_is_running();
    bool    show_batt          = (low_batt || !anim_running) && battery_show_active;
    bool    batt_warn          = unplugged_wireless && (!anim_running || low_batt) && (batt_pct < 30u || low_batt);

    if (low_batt) {
        for (uint8_t i = led_min; i < led_max; i++) {
            rgb_matrix_set_color(i, 0, 0, 0);
        }
    } else {
        hfd_anim_render(led_min, led_max, now);
        render_toggle_feedback(led_min, led_max, now);
    }

#if defined(ATTACKSHARK_M87_STRIP_MIRROR)
    if (show_batt) {
        render_battery_indicator();
    } else if (unplugged_wireless && (!anim_running || low_batt) && (batt_pct < 15u || low_batt)) {
        uint8_t r = ((now >> 9) & 1u) ? 255u : 0u;
        for (uint8_t i = 0u; i < M87_LIGHTBAR_LED_COUNT; i++) {
            sn32f2xx_set_lightbar_led(i, r, 0u, 0u);
        }
    }
#else
    (void)show_batt;
#endif

    if (batt_warn) {
        render_battery_warn(led_min, led_max, now, batt_pct < 15u, low_batt);
    }

    render_wireless_indicator(led_min, led_max, now, low_batt);

    if (low_batt && M87_LED_ESC >= led_min && M87_LED_ESC < led_max) {
        rgb_matrix_set_color(M87_LED_ESC, ((now >> 9) & 1u) ? 255u : 0u, 0, 0);
#if defined(ATTACKSHARK_M87_STRIP_MIRROR)
        sn32f2xx_mark_indicator_led(M87_LED_ESC);
#endif
    }
    return true;
}
#endif

#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_KEYREACTIVE_ENABLED)
void hfd_anim_reset_reactive_prism(void) {
    reactive_delta    = 0;
    reactive_ring_idx = 0;
    for (uint8_t i = 0; i < LED_HITS_TO_REMEMBER; i++) {
        reactive_ring_led[i] = NO_LED;
    }
}

uint8_t hfd_anim_get_reactive_delta(uint8_t led_index) {
    uint8_t idx = reactive_ring_idx;
    for (uint8_t n = 0; n < LED_HITS_TO_REMEMBER; n++) {
        idx = idx ? (uint8_t)(idx - 1u) : (uint8_t)(LED_HITS_TO_REMEMBER - 1u);
        if (reactive_ring_led[idx] == led_index) {
            return reactive_ring_delta[idx];
        }
    }
    return reactive_delta;
}
#endif

bool hfd_anim_render(uint8_t led_min, uint8_t led_max, uint32_t now) {
#if defined(M87_WAVE_F8_ENABLE)
    if (wave_active) {
        expand_effect_render(led_min, led_max, now, !allow_curtain_reveal);
    }
#else
    (void)led_min;
    (void)led_max;
    (void)now;
#endif

    return false;
}

bool hfd_anim_is_running(void) {
#if defined(M87_WAVE_F8_ENABLE)
    return wave_active;
#else
    return false;
#endif
}

void hfd_anim_flush_before_save(void) {
#if defined(M87_RGB_INERTIA_ENABLE)
    rgb_inertia_flush();
#endif
}

// ==========================================================================
// 5. ANIMATION TRIGGERS
// ==========================================================================

void power_on_wave_start(void) {
#if defined(M87_WAVE_F8_ENABLE)
    wave_start_time = timer_read32();
    wave_active     = true;
#endif
}

bool power_on_wave_is_active(void) {
#if defined(M87_WAVE_F8_ENABLE)
    return wave_active;
#else
    return false;
#endif
}

// ==========================================================================
// 6. EFFECT & INDICATOR RENDERING IMPLEMENTATIONS
// ==========================================================================

#if defined(M87_WAVE_F8_ENABLE)
static uint8_t f8_dist(uint8_t i) {
    uint8_t x  = g_led_config.point[i].x;
    uint8_t y  = g_led_config.point[i].y;
    uint8_t dx = (x > 130u) ? (uint8_t)(x - 130u) : (uint8_t)(130u - x);
    uint8_t dy = (y > 6u) ? (uint8_t)(y - 6u) : (uint8_t)(6u - y);
    uint8_t d  = sqrt16((uint16_t)dx * dx + ((uint16_t)dy * dy << 2));
    return (uint8_t)(((uint16_t)d * 348u) >> 8);
}

static bool expand_effect_render(uint8_t led_min, uint8_t led_max, uint32_t now, bool is_overlay) {
    if (!(m87_led_zone_mask & M87_ZONE_KEYLIGHT)) {
        allow_curtain_reveal = false;
        wave_active          = false;
        return false;
    }

    uint32_t elapsed = now - wave_start_time;
    if (elapsed >= WAVE_DURATION_TOTAL) {
        allow_curtain_reveal = false;
        wave_active          = false;
        return false;
    }

    uint8_t max_val = rgb_matrix_get_val();
    if (max_val < 130) {
        max_val = 130;
    }

    // Phase 1 (0..255ms): Core flash 0..63 around center (F8)
    if (elapsed < WAVE_DURATION_FLASH) {
        uint8_t  flash_t  = (uint8_t)elapsed;
        uint8_t  core_rad = (flash_t >> 2);
        uint16_t scale    = ((uint16_t)flash_t * max_val) >> 8;

        for (uint8_t i = led_min; i < led_max; i++) {
            uint8_t d = f8_dist(i);
            if (d > core_rad) {
                if (!is_overlay) {
                    rgb_matrix_set_color(i, 0, 0, 0);
                }
                continue;
            }
            uint8_t intensity = (d == 0) ? 255 : (uint8_t)((uint16_t)(core_rad - d) << 2);
            uint8_t b         = (uint8_t)(((uint16_t)intensity * scale) >> 8);
            uint8_t g         = b - (b >> 2);
            uint8_t r         = (d == 0) ? g : (b >> 1);

            if (is_overlay && b < 4) {
                continue;
            }
            rgb_matrix_set_color(i, r, g, b);
        }
        return true;
    }

    // Phase 2 (256..1023ms): Outward wave band (64 units thick)
    uint16_t expand_t   = (uint16_t)(elapsed - WAVE_DURATION_FLASH);
    uint16_t t          = (uint16_t)((expand_t * 85) >> 8);
    uint16_t inv_t      = 255 - t;
    uint16_t ease_out   = 255 - ((inv_t * inv_t) >> 8);
    uint16_t reveal_rad = ((uint32_t)ease_out * 245) >> 8;
    uint16_t front_rad  = reveal_rad + 64;

    for (uint8_t i = led_min; i < led_max; i++) {
        uint8_t d = f8_dist(i);

        if (d < reveal_rad) {
            continue;
        }
        if (d >= front_rad) {
            if (!is_overlay) {
                rgb_matrix_set_color(i, 0, 0, 0);
            }
            continue;
        }

        uint8_t pos = (uint8_t)(d - reveal_rad);
        uint8_t rim = (pos < 48) ? (pos + (pos >> 1)) : ((63 - pos) << 2);

        if (is_overlay && rim < 4) {
            continue;
        }

        uint8_t r = (uint8_t)(((uint16_t)rim * max_val) >> 7);
        uint8_t g = (rim > 24) ? (uint8_t)(((uint16_t)(rim - 24) * max_val) >> 6) : 0;
        uint8_t b = (rim >= 63) ? max_val : (uint8_t)(((uint16_t)rim * max_val) >> 6);

        rgb_matrix_set_color(i, r, g, b);
    }
    return true;
}
#endif

#if defined(RGB_MATRIX_ENABLE)
#    if defined(ATTACKSHARK_M87_STRIP_MIRROR)
static void render_battery_indicator(void) {
    uint8_t pct = ch582f_get_battery_level();
    uint8_t lit_count;
    uint8_t r, g;

    if (pct <= 15u) {
        lit_count = 1u;
        r         = 255u;
        g         = 0u;
    } else if (pct <= 33u) {
        lit_count = 2u;
        r         = 255u;
        g         = 80u;
    } else if (pct <= 50u) {
        lit_count = 3u;
        r         = 255u;
        g         = 200u;
    } else if (pct <= 67u) {
        lit_count = 4u;
        r         = 160u;
        g         = 255u;
    } else if (pct <= 84u) {
        lit_count = 5u;
        r         = 0u;
        g         = 255u;
    } else {
        lit_count = 6u;
        r         = 0u;
        g         = 255u;
    }

    for (uint8_t i = 0u; i < M87_LIGHTBAR_LED_COUNT; i++) {
        if (i < lit_count) {
            sn32f2xx_set_lightbar_led(i, r, g, 0u);
        } else {
            sn32f2xx_set_lightbar_led(i, 0u, 0u, 0u);
        }
    }
}
#    endif

static uint8_t feedback_read_flags(void) {
    uint8_t flags = 0u;
#    if defined(AUTO_SHIFT_ENABLE)
    if (get_autoshift_state()) {
        flags |= FB_FLAG_AUTOSHIFT;
    }
#    endif
    if (m87_socd_get_enabled()) {
        flags |= FB_FLAG_SOCD;
    }
    if (keymap_config.no_gui) {
        flags |= FB_FLAG_WINLOCK;
    }
    return flags;
}

static uint8_t feedback_get_custom_layer(void) {
    uint8_t layer = get_highest_layer(layer_state);
    return (layer >= 2u) ? layer : 0u;
}

static void feedback_trigger_blink(uint8_t target, uint8_t param, uint8_t r, uint8_t g, uint8_t b, uint8_t half_cycles) {
    if (m87_feedback_mode != M87_FEEDBACK_BLINK && m87_feedback_mode != M87_FEEDBACK_BOTH) {
        return;
    }
    fb_blink.start_time  = timer_read32();
    fb_blink.target      = target;
    fb_blink.param       = param;
    fb_blink.r           = r;
    fb_blink.g           = g;
    fb_blink.b           = b;
    fb_blink.half_cycles = half_cycles;
    fb_blink.active      = true;
}

static void feedback_poll_toggles(void) {
    uint8_t cur_flags = feedback_read_flags();
    uint8_t changed   = cur_flags ^ fb_prev_flags;
    fb_prev_flags     = cur_flags;

#    if defined(AUTO_SHIFT_ENABLE)
    if (changed & FB_FLAG_AUTOSHIFT) {
        if (cur_flags & FB_FLAG_AUTOSHIFT) {
            feedback_trigger_blink(FB_TARGET_AUTOSHIFT, 0u, 0u, 255u, 0u, FEEDBACK_BLINK_ON_HALVES);
        } else {
            feedback_trigger_blink(FB_TARGET_AUTOSHIFT, 0u, 255u, 0u, 0u, FEEDBACK_BLINK_OFF_HALVES);
        }
    }
#    endif
    if (changed & FB_FLAG_SOCD) {
        uint8_t groups = m87_socd_get_groups();
        if (cur_flags & FB_FLAG_SOCD) {
            feedback_trigger_blink(FB_TARGET_SOCD, groups, 0u, 255u, 255u, FEEDBACK_BLINK_ON_HALVES);
        } else {
            feedback_trigger_blink(FB_TARGET_SOCD, groups, 255u, 0u, 0u, FEEDBACK_BLINK_OFF_HALVES);
        }
    }
    if (changed & FB_FLAG_WINLOCK) {
        if (cur_flags & FB_FLAG_WINLOCK) {
            feedback_trigger_blink(FB_TARGET_WINLOCK, 0u, 255u, 0u, 0u, FEEDBACK_BLINK_ON_HALVES);
        } else {
            feedback_trigger_blink(FB_TARGET_WINLOCK, 0u, 0u, 255u, 0u, FEEDBACK_BLINK_OFF_HALVES);
        }
    }

    uint8_t cur_layer = feedback_get_custom_layer();
    if (cur_layer != fb_prev_layer) {
        if (cur_layer >= 2u) {
            feedback_trigger_blink(FB_TARGET_LAYER, cur_layer, 100u, 180u, 255u, FEEDBACK_BLINK_ON_HALVES);
        } else if (fb_prev_layer >= 2u) {
            feedback_trigger_blink(FB_TARGET_LAYER, fb_prev_layer, 255u, 100u, 0u, FEEDBACK_BLINK_OFF_HALVES);
        }
        fb_prev_layer = cur_layer;
    }

    if (fb_blink.active &&
        timer_elapsed32(fb_blink.start_time) >= ((uint32_t)fb_blink.half_cycles * FEEDBACK_BLINK_HALF_MS)) {
        fb_blink.active = false;
    }
}

static void set_feedback_key(uint8_t row, uint8_t col, uint8_t led_min, uint8_t led_max,
                             uint8_t r, uint8_t g, uint8_t b) {
    uint8_t led = g_led_config.matrix_co[row][col];
    if (led != NO_LED && led >= led_min && led < led_max) {
        rgb_matrix_set_color(led, r, g, b);
#    if defined(ATTACKSHARK_M87_STRIP_MIRROR)
        sn32f2xx_mark_indicator_led(led);
#    endif
    }
}

static void render_feedback_target(uint8_t target, uint8_t param, uint8_t led_min, uint8_t led_max,
                                   uint8_t r, uint8_t g, uint8_t b) {
    switch (target) {
#    if defined(AUTO_SHIFT_ENABLE)
        case FB_TARGET_AUTOSHIFT:
            set_feedback_key(4u, 0u, led_min, led_max, r, g, b);
            set_feedback_key(4u, 13u, led_min, led_max, r, g, b);
            break;
#    endif
        case FB_TARGET_SOCD: {
            uint8_t groups = param;
            if (groups == 0u) {
                groups = M87_SOCD_GROUP_AD | M87_SOCD_GROUP_WS;
            }
            if (groups & M87_SOCD_GROUP_AD) {
                set_feedback_key(3u, 1u, led_min, led_max, r, g, b);
                set_feedback_key(3u, 3u, led_min, led_max, r, g, b);
            }
            if (groups & M87_SOCD_GROUP_WS) {
                set_feedback_key(2u, 2u, led_min, led_max, r, g, b);
                set_feedback_key(3u, 2u, led_min, led_max, r, g, b);
            }
            if (groups & M87_SOCD_GROUP_LR) {
                set_feedback_key(5u, 14u, led_min, led_max, r, g, b);
                set_feedback_key(5u, 16u, led_min, led_max, r, g, b);
            }
            if (groups & M87_SOCD_GROUP_UD) {
                set_feedback_key(4u, 15u, led_min, led_max, r, g, b);
                set_feedback_key(5u, 15u, led_min, led_max, r, g, b);
            }
            break;
        }
        case FB_TARGET_WINLOCK:
            set_feedback_key(5u, 1u, led_min, led_max, r, g, b);
            break;

        case FB_TARGET_LAYER: {
            uint8_t col = (param > 9u) ? 9u : ((param < 1u) ? 1u : param);
            set_feedback_key(1u, col, led_min, led_max, r, g, b);
            break;
        }
        default:
            break;
    }
}

static void render_toggle_feedback(uint8_t led_min, uint8_t led_max, uint32_t now) {
    if (m87_feedback_mode == M87_FEEDBACK_OFF) {
        return;
    }

    if (m87_feedback_mode == M87_FEEDBACK_STATIC || m87_feedback_mode == M87_FEEDBACK_BOTH) {
#    if defined(AUTO_SHIFT_ENABLE)
        if (get_autoshift_state()) {
            render_feedback_target(FB_TARGET_AUTOSHIFT, 0u, led_min, led_max, 0u, 255u, 0u);
        }
#    endif
        if (m87_socd_get_enabled()) {
            render_feedback_target(FB_TARGET_SOCD, m87_socd_get_groups(), led_min, led_max, 0u, 255u, 255u);
        }
        if (keymap_config.no_gui) {
            render_feedback_target(FB_TARGET_WINLOCK, 0u, led_min, led_max, 255u, 0u, 0u);
        }
        uint8_t cur_layer = feedback_get_custom_layer();
        if (cur_layer >= 2u) {
            render_feedback_target(FB_TARGET_LAYER, cur_layer, led_min, led_max, 100u, 180u, 255u);
        }
    }

    if (fb_blink.active &&
        (m87_feedback_mode == M87_FEEDBACK_BLINK || m87_feedback_mode == M87_FEEDBACK_BOTH)) {
        uint32_t elapsed = now - fb_blink.start_time;
        uint32_t total   = (uint32_t)fb_blink.half_cycles * FEEDBACK_BLINK_HALF_MS;
        if (elapsed >= total) {
            fb_blink.active = false;
            return;
        }
        uint16_t rem  = (uint16_t)elapsed;
        uint8_t  step = 0u;
        while (rem >= FEEDBACK_BLINK_HALF_MS) {
            rem -= FEEDBACK_BLINK_HALF_MS;
            step++;
        }
        if ((step & 1u) == 0u) {
            render_feedback_target(fb_blink.target, fb_blink.param, led_min, led_max,
                                   fb_blink.r, fb_blink.g, fb_blink.b);
        } else {
            render_feedback_target(fb_blink.target, fb_blink.param, led_min, led_max, 0u, 0u, 0u);
        }
    }
}

static void render_battery_warn(uint8_t led_min, uint8_t led_max, uint32_t now, bool critical, bool low_batt) {
    uint8_t start = (led_min > M87_LED_BATT_WARN_START) ? led_min : M87_LED_BATT_WARN_START;
    uint8_t end   = (led_max < M87_LED_BATT_WARN_END) ? led_max : M87_LED_BATT_WARN_END;
    if (start >= end) {
        return;
    }

    uint8_t max_v = rgb_matrix_config.hsv.v;
    if (max_v < 80u) {
        max_v = 80u;
    }

    uint8_t r, g;
    if (low_batt) {
        r = ((now >> 9) & 1u) ? max_v : 0u;
        g = 0u;
    } else {
        uint8_t phase  = (uint8_t)(now >> 3);
        uint8_t tri    = (phase & 0x80u) ? (uint8_t)(255u - ((phase & 0x7Fu) << 1)) : (uint8_t)(phase << 1);
        uint8_t breath = (uint8_t)(((uint16_t)(55u + (((uint16_t)tri * 200u) >> 8)) * max_v) >> 8);
        r              = breath;
        g              = critical ? 0u : (uint8_t)(breath >> 2);
    }

    for (uint8_t idx = start; idx < end; idx++) {
        rgb_matrix_set_color(idx, r, g, 0);
#if defined(ATTACKSHARK_M87_STRIP_MIRROR)
        sn32f2xx_mark_indicator_led(idx);
#endif
    }
}

static void render_wireless_indicator(uint8_t led_min, uint8_t led_max, uint32_t now, bool low_batt) {
    if (M87_LED_MODE < led_min || M87_LED_MODE >= led_max) {
        return;
    }

    connect_mode_t cur_mode = ch582f_get_mode();
    if (cur_mode != M87_BT_MODE && cur_mode != M87_24G_MODE) {
        rgb_matrix_set_color(M87_LED_MODE, 0, 0, 0);
        return;
    }

    uint8_t r = 0, g = 255, b = 0; // 2.4G = Green
    if (cur_mode == M87_BT_MODE) {
        static const uint8_t bt_colors[3][3] = {
            {0,   0,   255}, // BT1: Blue
            {0,   255, 255}, // BT2: Cyan
            {255, 0,   255}  // BT3: Magenta
        };
        uint8_t prf = (uint8_t)ch582f_get_bt_profile();
        if (prf > 2) prf = 0;
        r = bt_colors[prf][0];
        g = bt_colors[prf][1];
        b = bt_colors[prf][2];
    }

    if (ch582f_is_pairing()) {
        bool on = (now >> 8) & 1;
        rgb_matrix_set_color(M87_LED_MODE, on ? r : 0, on ? g : 0, on ? b : 0);
        return;
    }

    uint32_t elapsed = now - ch582f_get_connected_time();
    if (!ch582f_is_connected()) {
        if (elapsed < 5000) {
            bool on = (now >> 9) & 1;
            rgb_matrix_set_color(M87_LED_MODE, on ? r : 0, on ? g : 0, on ? b : 0);
            return;
        }
    } else if (elapsed < 2000) {
        rgb_matrix_set_color(M87_LED_MODE, r, g, b);
        return;
    }

    if (low_batt) {
        rgb_matrix_set_color(M87_LED_MODE, ((now >> 9) & 1u) ? 255u : 0u, 0, 0);
    } else {
        rgb_matrix_set_color(M87_LED_MODE, 0, 0, 0);
    }
}
#endif

// ==========================================================================
// 7. INERTIA HELPERS
// ==========================================================================

#if defined(M87_RGB_INERTIA_ENABLE)
static void rgb_inertia_sync(void) {
    cancel_deferred_exec(rgb_inertia_token);
    rgb_inertia_token = INVALID_DEFERRED_TOKEN;
    rgb_target_hue    = rgb_matrix_config.hsv.h;
    rgb_target_val    = rgb_matrix_config.hsv.v;
    rgb_target_spd    = rgb_matrix_config.speed;
}

static void rgb_inertia_flush(void) {
    if (rgb_inertia_token != INVALID_DEFERRED_TOKEN) {
        cancel_deferred_exec(rgb_inertia_token);
        rgb_inertia_token       = INVALID_DEFERRED_TOKEN;
        rgb_matrix_config.hsv.h = rgb_target_hue;
        rgb_matrix_config.hsv.v = rgb_target_val;
        rgb_matrix_config.speed = rgb_target_spd;
    }
}

static void rgb_inertia_step(uint8_t *cfg_val, uint8_t *target_val, void (*step_fn)(void)) {
    if (timer_elapsed32(rgb_adj_cooldown_timer) < RGB_ADJ_COOLDOWN_MS) {
        return;
    }
    rgb_adj_cooldown_timer = timer_read32();
    bool active            = (rgb_inertia_token != INVALID_DEFERRED_TOKEN);
    if (!active) {
        rgb_target_hue = rgb_matrix_config.hsv.h;
        rgb_target_val = rgb_matrix_config.hsv.v;
        rgb_target_spd = rgb_matrix_config.speed;
    }
    uint8_t cur = *cfg_val;
    *cfg_val    = *target_val;
    step_fn();
    *target_val = *cfg_val;
    *cfg_val    = cur;

    if (!active) {
        rgb_inertia_token = defer_exec(RGB_INERTIA_TICK_MS, rgb_inertia_callback, NULL);
    }
}

static uint8_t step_toward_u8(uint8_t cur, uint8_t target, uint8_t step) {
    if (cur < target) {
        uint8_t diff = target - cur;
        return cur + ((diff < step) ? diff : step);
    } else if (cur > target) {
        uint8_t diff = cur - target;
        return cur - ((diff < step) ? diff : step);
    }
    return cur;
}
#endif
