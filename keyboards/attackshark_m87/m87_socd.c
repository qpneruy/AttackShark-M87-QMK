// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "quantum.h"
#include "hfd2201kba.h"
#include "m87_socd.h"

typedef struct {
    uint8_t keys[2];
    uint8_t group_mask;
    bool    held[2];
    bool    sent[2];
} m87_socd_pair_t;

static bool            socd_enabled = false;
static m87_socd_mode_t socd_mode    = M87_SOCD_MODE_LAST_INPUT;
static uint8_t         socd_groups  = M87_SOCD_GROUP_DEFAULT;

static m87_socd_pair_t socd_pairs[] = {
    { { KC_A, KC_D }, M87_SOCD_GROUP_AD, { false, false }, { false, false } },
    { { KC_W, KC_S }, M87_SOCD_GROUP_WS, { false, false }, { false, false } },
    { { KC_LEFT, KC_RGHT }, M87_SOCD_GROUP_LR, { false, false }, { false, false } },
    { { KC_UP, KC_DOWN }, M87_SOCD_GROUP_UD, { false, false }, { false, false } },
};

#define SOCD_PAIR_COUNT (sizeof(socd_pairs) / sizeof(socd_pairs[0]))
#define SOCD_GROUP_ALL  (M87_SOCD_GROUP_AD | M87_SOCD_GROUP_WS | M87_SOCD_GROUP_LR | M87_SOCD_GROUP_UD)

static void pair_apply_sent(m87_socd_pair_t *pair, bool want0, bool want1) {
    bool want[2] = { want0, want1 };
    bool changed = false;

    for (uint8_t i = 0u; i < 2u; i++) {
        if (pair->sent[i] != want[i]) {
            if (want[i]) {
                add_key(pair->keys[i]);
            } else {
                del_key(pair->keys[i]);
            }
            pair->sent[i] = want[i];
            changed       = true;
        }
    }

    if (changed) {
        send_keyboard_report();
    }
}

static void release_pair(m87_socd_pair_t *pair) {
    pair_apply_sent(pair, false, false);
    pair->held[0] = false;
    pair->held[1] = false;
}

static void release_all_pairs(void) {
    for (uint8_t i = 0u; i < SOCD_PAIR_COUNT; i++) {
        release_pair(&socd_pairs[i]);
    }
}

bool m87_socd_get_enabled(void) {
    return socd_enabled;
}

void m87_socd_set_enabled(bool enable) {
    if (!enable && socd_enabled) {
        release_all_pairs();
    }
    socd_enabled = enable;
}

m87_socd_mode_t m87_socd_get_mode(void) {
    return socd_mode;
}

void m87_socd_set_mode(m87_socd_mode_t mode) {
    mode = (mode != M87_SOCD_MODE_LAST_INPUT) ? M87_SOCD_MODE_NEUTRAL : M87_SOCD_MODE_LAST_INPUT;
    if (mode != socd_mode) {
        release_all_pairs();
        socd_mode = mode;
    }
}

uint8_t m87_socd_get_groups(void) {
    return socd_groups;
}

void m87_socd_set_groups(uint8_t groups) {
    groups &= SOCD_GROUP_ALL;
    for (uint8_t i = 0u; i < SOCD_PAIR_COUNT; i++) {
        if (!(groups & socd_pairs[i].group_mask)) {
            release_pair(&socd_pairs[i]);
        }
    }
    socd_groups = groups;
}

void m87_socd_clear_state(void) {
    for (uint8_t i = 0u; i < SOCD_PAIR_COUNT; i++) {
        socd_pairs[i].held[0] = false;
        socd_pairs[i].held[1] = false;
        socd_pairs[i].sent[0] = false;
        socd_pairs[i].sent[1] = false;
    }
}

bool m87_socd_process_record(uint16_t keycode, keyrecord_t *record) {
    if (keycode == SOCD_TOGG) {
        if (record->event.pressed) {
            m87_socd_set_enabled(!socd_enabled);
        }
        return false;
    }

    if (keycode > 0xFFu) {
        return true;
    }

    m87_socd_pair_t *pair = NULL;
    uint8_t          idx  = 0u;
    for (uint8_t i = 0u; i < SOCD_PAIR_COUNT; i++) {
        if (socd_pairs[i].keys[0] == (uint8_t)keycode) {
            pair = &socd_pairs[i];
            idx  = 0u;
            break;
        }
        if (socd_pairs[i].keys[1] == (uint8_t)keycode) {
            pair = &socd_pairs[i];
            idx  = 1u;
            break;
        }
    }

    if (!pair) {
        return true;
    }

    if (!record->event.pressed) {
        if (!pair->held[idx]) {
            return true;
        }
        pair->held[idx] = false;
        pair_apply_sent(pair, pair->held[0], pair->held[1]);
        return false;
    }

    if (!socd_enabled || !(socd_groups & pair->group_mask)) {
        return true;
    }

    if (get_mods() & (MOD_MASK_CTRL | MOD_MASK_ALT | MOD_MASK_GUI)) {
        return true;
    }

    uint8_t other   = (uint8_t)(idx ^ 1u);
    pair->held[idx] = true;

    bool want[2] = { false, false };
    if (!pair->held[other] || socd_mode == M87_SOCD_MODE_LAST_INPUT) {
        want[idx] = true;
    }

    pair_apply_sent(pair, want[0], want[1]);
    return false;
}
