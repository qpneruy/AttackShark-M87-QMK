// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "action.h"

extern volatile uint8_t m87_led_zone_mask;

typedef enum {
    M87_FEEDBACK_BLINK  = 0,
    M87_FEEDBACK_STATIC = 1,
    M87_FEEDBACK_BOTH   = 2,
    M87_FEEDBACK_OFF    = 3
} m87_feedback_mode_t;

uint8_t             m87_get_user_zone_mask(void);
void                m87_set_user_zone_mask(uint8_t mask);
m87_feedback_mode_t m87_get_feedback_mode(void);
void                m87_set_feedback_mode(m87_feedback_mode_t mode);
void                m87_set_usb_suspended(bool suspended);

void    hfd_anim_init(void);
void    hfd_anim_task(void);
bool    hfd_anim_process_record(uint16_t keycode, keyrecord_t *record);
bool    hfd_anim_render(uint8_t led_min, uint8_t led_max, uint32_t now);
bool    hfd_anim_is_running(void);
void    hfd_anim_flush_before_save(void);
#if defined(RGB_MATRIX_ENABLE) && defined(RGB_MATRIX_KEYREACTIVE_ENABLED)
uint8_t hfd_anim_get_reactive_delta(uint8_t led_index);
void    hfd_anim_reset_reactive_prism(void);
#endif

#if defined(M87_CUSTOM_ANIMATIONS_ENABLE) && defined(M87_WAVE_F8_ENABLE)
void power_on_wave_start(void);
bool power_on_wave_is_active(void);
#else
static inline void power_on_wave_start(void) {}
static inline bool power_on_wave_is_active(void) { return false; }
#endif
