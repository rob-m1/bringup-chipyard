#include <stdint.h>
#include "mmio.h"

// Exact ScumConfig DTS address: gpio@10010000
#define GPIO0_BASE       0x10010000UL
#define GPIO_OUTPUT_EN   0x08
#define GPIO_OUTPUT_VAL  0x0C

int main(void) {
    reg_write32(GPIO0_BASE + GPIO_OUTPUT_EN, 0xFFFFFFFFU);

    // Toggle all GPIO pins 10 times for oscilloscope / logic analyzer verification
    for (int pulse = 0; pulse < 10; pulse++) {
        reg_write32(GPIO0_BASE + GPIO_OUTPUT_VAL, 0xFFFFFFFFU);
        asm volatile ("fence rw, rw" ::: "memory");
        for (int i = 0; i < 64; i++) { asm volatile ("nop"); }

        reg_write32(GPIO0_BASE + GPIO_OUTPUT_VAL, 0x00000000U);
        asm volatile ("fence rw, rw" ::: "memory");
        for (int i = 0; i < 64; i++) { asm volatile ("nop"); }
    }

    return 0;
}
