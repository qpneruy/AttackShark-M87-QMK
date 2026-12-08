// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define M87_WIRELESS_ECO_DEFAULT_MINS 5u

extern bool    wireless_eco_enabled;
extern uint8_t wireless_eco_mins;

static inline bool m87_get_wireless_eco(void) {
    return wireless_eco_enabled;
}

static inline void m87_set_wireless_eco(const bool enable) {
    wireless_eco_enabled = enable;
}

static inline uint8_t m87_get_wireless_eco_mins(void) {
    return wireless_eco_mins;
}

static inline void m87_set_wireless_eco_mins(const uint8_t mins) {
    wireless_eco_mins = (mins >= 1u && mins <= 10u) ? mins : M87_WIRELESS_ECO_DEFAULT_MINS;
}

bool m87_wireless_eco_active(void);
bool m87_any_key_pressed(void);
void m87_sleep_task(void);
