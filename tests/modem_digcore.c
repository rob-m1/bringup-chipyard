#include <stdint.h>
#include "mmio.h"
#include "baseband.h"

#define UART0_BASE   0x10020000UL
#define UART_TXDATA  0x00
#define UART_TXCTRL  0x08
#define UART_DIV     0x18

#define NUM_PACKETS 5
#define BEAT_BYTES  8U

// Bit 0 (0x1) = digital loopback mask bit 0
// Bit 1 (0x2) = modem.io.control.bleLoopback (connects TX to RX in BMC.scala)
#define LOOPBACK_MASK 0x3U

#define BLE_ADV_ACCESS_ADDR 0x8E89BED6U
#define BLE_ADV_CRC_INIT    0x00555555U

static const uint8_t packet_sizes[NUM_PACKETS] = {4, 8, 16, 32, 128};
static uint8_t dma_buffer[512] __attribute__((aligned(64)));

static inline void riscv_fence(void) {
    asm volatile ("fence rw, rw" ::: "memory");
}

static void uart_init(void) {
    reg_write32(UART0_BASE + UART_DIV, 0x17B);
    riscv_fence();
    reg_write32(UART0_BASE + UART_TXCTRL, 0x1);
    riscv_fence();
}

static void uart_putc(char c) {
    while ((int32_t)reg_read32(UART0_BASE + UART_TXDATA) < 0) { }
    reg_write32(UART0_BASE + UART_TXDATA, (uint8_t)c);
}

static void uart_puts(const char *s) {
    while (*s) {
        uart_putc(*s++);
    }
}

static void uart_put_uint(uint32_t val) {
    char buf[11];
    int i = 10;
    buf[i] = '\0';
    if (val == 0) {
        uart_putc('0');
        return;
    }
    while (val > 0 && i > 0) {
        buf[--i] = '0' + (val % 10U);
        val /= 10U;
    }
    uart_puts(&buf[i]);
}

static void uart_put_hex(uint32_t val) {
    const char hex[] = "0123456789ABCDEF";
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        uart_putc(hex[(val >> shift) & 0xFU]);
    }
}

static inline void issue_baseband_debug(uint32_t addr, uint32_t total_bytes, uint8_t mask) {
    reg_write32(BASEBAND_ADDITIONAL_DATA, addr);
    reg_write32(BASEBAND_INST, BASEBAND_INSTRUCTION(BASEBAND_DEBUG, mask, total_bytes));
}

// Poll STATUS0 until controller_state returns to s_idle (0),
// popping RXFINISH (0x38) as soon as rx_controller_state enters s_rxFinish (3).
static int wait_controller_idle(uint32_t max_polls, uint32_t *rx_msg_out) {
    for (uint32_t i = 0; i < max_polls; i++) {
        uint32_t st0 = reg_read32(BASEBAND_STATUS0);
        uint32_t rx_ctrl_state = (st0 >> 8) & 0x7U;
        uint32_t tx_ctrl_state = (st0 >> 11) & 0x3U;
        uint32_t ctrl_state    = (st0 >> 13) & 0x7U;

        if (rx_ctrl_state == 3U) { // s_rxFinish: pop decoupled message so RX FSM asserts done
            uint32_t msg = baseband_rxfinish_message();
            if (rx_msg_out) {
                *rx_msg_out = msg;
            }
        } else if (rx_ctrl_state == 2U) { // s_error
            (void)baseband_rxerror_message();
            return -2;
        } else if (tx_ctrl_state == 2U) { // s_error
            (void)baseband_txerror_message();
            return -3;
        }

        if (ctrl_state == 0U) {
            return 0;
        }
    }
    return -1; // Timed out
}

int main(void) {
    uart_init();

    uint32_t buf_phy_addr = (uint32_t)(uintptr_t)dma_buffer;

    // 1. Configure BLE PHY constants via ISA commands (uses 0x8000/0x8004 only)
    baseband_configure(BASEBAND_CONFIG_RADIO_MODE, BASEBAND_MODE_BLE);
    baseband_configure(BASEBAND_CONFIG_ACCESS_ADDRESS, BLE_ADV_ACCESS_ADDR);
    baseband_configure(BASEBAND_CONFIG_CRC_SEED, BLE_ADV_CRC_INIT);
    baseband_configure(BASEBAND_CONFIG_BLE_CHANNEL_INDEX, 37);
    riscv_fence();

    for (int pkt = 0; pkt < NUM_PACKETS; pkt++) {
        uint8_t total_size = packet_sizes[pkt];
        uint8_t base_pattern = 0xA0 + (pkt << 4);

        uart_puts("pkt size: ");
        uart_put_uint(total_size);
        uart_puts("\r\n");

        // Exact RTL destination offset: (addr + totalBytes + beatBytes) & ~(beatBytes - 1)
        uint32_t rx_offset = (total_size + BEAT_BYTES) & ~(BEAT_BYTES - 1U);

        // 2. Populate TX region [0 .. total_size - 1]
        dma_buffer[0] = 0x02;               // BLE PDU header byte 0
        dma_buffer[1] = total_size - 2;     // BLE PDU payload length
        for (uint32_t i = 2; i < total_size; i++) {
            dma_buffer[i] = (uint8_t)(base_pattern + i);
        }

        // 3. Clear RX region + 3-byte BLE CRC + set overrun canary
        for (uint32_t i = 0; i < total_size + 3U; i++) {
            dma_buffer[rx_offset + i] = 0x00;
        }
        dma_buffer[rx_offset + total_size + 3U] = 0xFF;
        riscv_fence();

        // 4. Fire DEBUG_CMD with loopback mask 0x3 (enables bleLoopback)
        issue_baseband_debug(buf_phy_addr, total_size, LOOPBACK_MASK);
        riscv_fence();

        // 5. Wait for Controller FSM to finish s_debug (popping RXFINISH when rx_ctrl_state == 3)
        uint32_t rx_msg = 0;
        int rc = wait_controller_idle(500000U, &rx_msg);
        if (rc != 0) {
            uint32_t st0 = reg_read32(BASEBAND_STATUS0);
            uart_puts("ERR: wait rc=");
            uart_put_uint((uint32_t)(-rc));
            uart_puts(" st0=");
            uart_put_hex(st0);
            uart_puts("\r\n");
            return ((pkt + 1) << 24) | (0xFF << 16) | (st0 & 0xFFFFU);
        }
        riscv_fence();

        volatile uint8_t *rx_buf = (volatile uint8_t *)&dma_buffer[rx_offset];

        // 6. Verify exact byte-for-byte match
        for (uint32_t i = 0; i < total_size; i++) {
            if (rx_buf[i] != dma_buffer[i]) {
                uart_puts("ERR: data mismatch\r\n");
                return ((pkt + 1) << 16) | ((i + 1) << 8) | rx_buf[i];
            }
        }

        // 7. Verify no overrun past rx_offset + total_size + 3U (PDU + 3B BLE CRC)
        if (dma_buffer[rx_offset + total_size + 3U] != 0xFF) {
            uart_puts("ERR: buffer overrun\r\n");
            return ((pkt + 1) << 16) | 0xEE00 | dma_buffer[rx_offset + total_size + 3U];
        }
        uart_puts("PASS\r\n");
    }

    uart_puts("All pkts pass\r\n");

    // Allow UART TX FIFO time to drain before HTIF $finish
    for (volatile int i = 0; i < 3000; i++) {
        asm volatile ("nop");
    }

    return 0;
}
