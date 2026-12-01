#include <stdint.h>

static volatile uint32_t scratch_buf[128];

int main(void) {
    // 1. Verify core clock & mcycle CSR advancing
    uint32_t c0, c1;
    asm volatile ("csrr %0, mcycle" : "=r"(c0));
    for (int i = 0; i < 64; i++) {
        asm volatile ("nop");
    }
    asm volatile ("csrr %0, mcycle" : "=r"(c1));
    if (c1 <= c0) {
        return 0x10;
    }

    // 2. Verify 32-bit word writes/reads across scratchpad
    for (uint32_t i = 0; i < 128; i++) {
        scratch_buf[i] = 0xA5A50000U ^ (i * 0x01010101U);
    }
    asm volatile ("fence rw, rw" ::: "memory");

    for (uint32_t i = 0; i < 128; i++) {
        if (scratch_buf[i] != (0xA5A50000U ^ (i * 0x01010101U))) {
            return (int)(0x2000U | i);
        }
    }

    // 3. Verify 8-bit byte-lane write strobes
    volatile uint8_t *b = (volatile uint8_t *)&scratch_buf[0];
    b[0] = 0x11; b[1] = 0x22; b[2] = 0x33; b[3] = 0x44;
    asm volatile ("fence rw, rw" ::: "memory");
    if (scratch_buf[0] != 0x44332211U) {
        return 0x30;
    }

    return 0; // Signals PASS via HTIF tohost over serialTL
}
