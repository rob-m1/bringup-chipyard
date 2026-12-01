#include <stdint.h>
#include "mmio.h"

#define UART0_BASE   0x10020000UL
#define UART_TXDATA  0x00
#define UART_TXCTRL  0x08
#define UART_DIV     0x18

static void uart_puts(const char *s) {
    while (*s) {
        while ((int32_t)reg_read32(UART0_BASE + UART_TXDATA) < 0) { }
        reg_write32(UART0_BASE + UART_TXDATA, (uint8_t)*s++);
    }
}

int main(void) {
    // Match UARTAdapter.sv .io_div(16'h17B) = 379
    reg_write32(UART0_BASE + UART_DIV, 0x17B);
    asm volatile ("fence rw, rw" ::: "memory");
    reg_write32(UART0_BASE + UART_TXCTRL, 0x1);
    asm volatile ("fence rw, rw" ::: "memory");

    uart_puts("SCuM v26 boot OK\r\n");

    // Allow ~18 chars * 10 bits * 380 cycles = ~68,400 cycles to shift out before $finish
    for (volatile int i = 0; i < 2500; i++) {
        asm volatile ("nop");
    }

    return 0;
}
