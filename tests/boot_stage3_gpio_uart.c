#include <stdint.h>
#include "mmio.h"

#define GPIO0_BASE       0x10012000UL
#define GPIO_OUTPUT_EN   0x08
#define GPIO_OUTPUT_VAL  0x0C

#define UART0_BASE       0x10013000UL
#define UART_TXDATA      0x00
#define UART_TXCTRL      0x08
#define UART_DIV         0x18

static void uart_puts(const char *s) {
    while (*s) {
        while ((int32_t)reg_read32(UART0_BASE + UART_TXDATA) < 0) { }
        reg_write32(UART0_BASE + UART_TXDATA, (uint8_t)*s++);
    }
}

int main(void) {
    // 1. Toggle GPIO outputs (check physical pin on oscilloscope/logic analyzer)
    reg_write32(GPIO0_BASE + GPIO_OUTPUT_EN, 0xFFFFFFFFU);
    for (int pulse = 0; pulse < 10; pulse++) {
        reg_write32(GPIO0_BASE + GPIO_OUTPUT_VAL, 0xFFFFFFFFU);
        asm volatile ("fence rw, rw" ::: "memory");
        for (int i = 0; i < 64; i++) { asm volatile ("nop"); }

        reg_write32(GPIO0_BASE + GPIO_OUTPUT_VAL, 0x00000000U);
        asm volatile ("fence rw, rw" ::: "memory");
        for (int i = 0; i < 64; i++) { asm volatile ("nop"); }
    }

    // 2. Transmit banner over UART0
    reg_write32(UART0_BASE + UART_DIV, 16);
    reg_write32(UART0_BASE + UART_TXCTRL, 0x1);
    asm volatile ("fence rw, rw" ::: "memory");
    uart_puts("SCuM v26 boot OK\r\n");

    return 0;
}
