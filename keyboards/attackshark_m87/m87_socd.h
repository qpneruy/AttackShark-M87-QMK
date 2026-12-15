// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "action.h"

typedef enum {
    M87_SOCD_MODE_LAST_INPUT = 0,
    M87_SOCD_MODE_NEUTRAL    = 1,
} m87_socd_mode_t;

#define M87_SOCD_GROUP_AD      (1u << 0)
#define M87_SOCD_GROUP_WS      (1u << 1)
#define M87_SOCD_GROUP_LR      (1u << 2)
#define M87_SOCD_GROUP_UD      (1u << 3)
#define M87_SOCD_GROUP_DEFAULT (M87_SOCD_GROUP_AD | M87_SOCD_GROUP_WS)

bool            m87_socd_get_enabled(void);
void            m87_socd_set_enabled(bool enable);
m87_socd_mode_t m87_socd_get_mode(void);
void            m87_socd_set_mode(m87_socd_mode_t mode);
uint8_t         m87_socd_get_groups(void);
void            m87_socd_set_groups(uint8_t groups);
void            m87_socd_clear_state(void);
bool            m87_socd_process_record(uint16_t keycode, keyrecord_t *record);
