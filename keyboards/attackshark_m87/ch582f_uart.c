// Copyright 2026 HuuTinh (@qpneruy)
// SPDX-License-Identifier: GPL-2.0-or-later

#include "ch582f_uart.h"
#include <hal.h>
#include "SN32F240B.h"
#include "ch582f_protocol.h"
#include "wait.h"

#define UART_LS_RDR        (1u << 0)
#define UART_LS_DATA_ERR   0x1Cu /* PE | FE | BI (OE does not corrupt current RB byte) */
#define UART_LS_THRE       (1u << 5)
#define UART_LS_TEMT       (1u << 6)
#define UART_IE_RX         0x05u /* RDAIE | RLSIE */
#define UART_RX_RING_SIZE  16u
#define UART_UART2_IRQ_PRIO 2u

static uint8_t          rx_ring[UART_RX_RING_SIZE];
static volatile uint8_t rx_head = 0u;
static volatile uint8_t rx_tail = 0u;
static uint8_t          rx_buf[3];
static uint8_t          rx_idx = 0;

static bool is_rx_header(uint8_t b);
static bool uart2_read_byte_fast(uint8_t *b);

OSAL_IRQ_HANDLER(SN32_UART2_HANDLER) {
    OSAL_IRQ_PROLOGUE();
    (void)SN_UART2->II;
    for (;;) {
        uint32_t ls = SN_UART2->LS;
        if (!(ls & UART_LS_RDR)) {
            break;
        }
        uint8_t raw = (uint8_t)(SN_UART2->RB & 0xFFu);
        if (!(ls & UART_LS_DATA_ERR)) {
            uint8_t head = rx_head;
            uint8_t next = (uint8_t)((head + 1u) & (UART_RX_RING_SIZE - 1u));
            if (next != rx_tail) {
                rx_ring[head] = raw;
                rx_head       = next;
            }
        }
    }
    OSAL_IRQ_EPILOGUE();
}

void uart2_init(void) {
    SN_SYS0->SWDCTRL  |= 1;
    SN_SYS1->AHBCLKEN |= (1 << 18);
    SN_GPIO0->BSET     = 3u;

    SN_UART2->LC  = 0x83;
    SN_UART2->FD  = 0;
    SN_UART2->DLM = 0;
    SN_UART2->DLL = 26; // 48MHz / (16 * 26) = 115200 bps

    SN_UART2->LC       = 0x03;
    SN_UART2->FIFOCTRL = 0x07;
    SN_UART2->CTRL     = 0xC1;

    SN_GPIO0->MODE &= ~0x00000003;
    SN_GPIO0->CFG  &= ~0x0000000F;
    wait_ms(10);

    for (uint8_t n = 0; n < 16u && (SN_UART2->LS & UART_LS_RDR); n++) {
        (void)SN_UART2->RB;
    }
    (void)SN_UART2->II;
    rx_head = 0u;
    rx_tail = 0u;
    rx_idx  = 0u;

    SN_UART2->IE = UART_IE_RX;
    NVIC_ClearPendingIRQ(UART2_IRQn);
    nvicEnableVector(SN32_UART2_NUMBER, UART_UART2_IRQ_PRIO);
}

void uart2_write_buf_fast(const uint8_t *data, uint8_t len) {
    for (uint8_t i = 0u; i < len; i++) {
        uint32_t uart_timeout = 50000u;
        while (!(SN_UART2->LS & UART_LS_THRE) && --uart_timeout) {
        }
        SN_UART2->TH = data[i];
    }
}

// Blocks (bounded) until the last stop bit has left the shifter.
void uart2_wait_tx_idle(void) {
    uint32_t uart_timeout = 50000;
    while (!(SN_UART2->LS & UART_LS_TEMT) && --uart_timeout) {
    }
}

// Drops RX FIFO contents and any partially parsed frame without touching TX FIFO.
void uart2_flush_rx(void) {
    osalSysLock();
    SN_UART2->FIFOCTRL = 0x01;
    for (uint8_t n = 0; n < 16u && (SN_UART2->LS & UART_LS_RDR); n++) {
        (void)SN_UART2->RB;
    }
    (void)SN_UART2->II;
    NVIC_ClearPendingIRQ(UART2_IRQn);
    rx_head = 0u;
    rx_tail = 0u;
    rx_idx  = 0;
    osalSysUnlock();
}

static bool uart2_read_byte_fast(uint8_t *b) {
    uint8_t tail = rx_tail;
    if (tail == rx_head) {
        return false;
    }
    *b      = rx_ring[tail];
    rx_tail = (uint8_t)((tail + 1u) & (UART_RX_RING_SIZE - 1u));
    return true;
}

bool uart2_poll_packet(uint8_t *header, uint8_t *param, bool *is_ack) {
    uint8_t b;

    while (uart2_read_byte_fast(&b)) {
        if (rx_idx == 0) {
            if (is_rx_header(b)) {
                rx_buf[0] = b;
                rx_idx    = 1;
            }
            continue;
        }

        rx_buf[rx_idx++] = b;
        if (rx_idx < 3) {
            continue;
        }

        uint8_t hdr   = rx_buf[0];
        uint8_t prm   = rx_buf[1];
        uint8_t cksum = rx_buf[2];

        if (hdr == CH582F_RX_HDR_ACK && prm == '\r' && cksum == '\n') {
            *header = hdr;
            *param  = prm;
            *is_ack = true;
            rx_idx  = 0;
            return true;
        }

        if (hdr != CH582F_RX_HDR_ACK && cksum == (uint8_t)(hdr + prm)) {
            *header = hdr;
            *param  = prm;
            *is_ack = false;
            rx_idx  = 0;
            return true;
        }

        if (is_rx_header(prm)) {
            rx_buf[0] = prm;
            rx_buf[1] = cksum;
            rx_idx    = 2;
        } else if (is_rx_header(cksum)) {
            rx_buf[0] = cksum;
            rx_idx    = 1;
        } else {
            rx_idx = 0;
        }
    }

    return false;
}

static bool is_rx_header(const uint8_t b) {
    return b == CH582F_RX_HDR_STATUS  ||
           b == CH582F_RX_HDR_LED     ||
           b == CH582F_RX_HDR_BATTERY ||
           b == CH582F_RX_HDR_ACK;
}
