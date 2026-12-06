#include "arch/riscv/plic.h"

#define PLIC_PRIORITY_UART   ((volatile uint32_t*)0x0c000028UL)
#define PLIC_ENABLE_UART     ((volatile uint32_t*)0x0c002080UL)
#define PLIC_THRESHOLD_S     ((volatile uint32_t*)0x0c201000UL)
#define PLIC_CLAIM_S         ((volatile uint32_t*)0x0c201004UL)

void plic_enable_uart(void) {
    *PLIC_PRIORITY_UART = 1;
    *PLIC_THRESHOLD_S = 0;
    *PLIC_ENABLE_UART = *PLIC_ENABLE_UART | (1U << PLIC_UART_IRQ);
    asm volatile("fence iorw, iorw" ::: "memory");
}

uint32_t plic_claim(void) {
    return *PLIC_CLAIM_S;
}

void plic_complete(
    uint32_t source
) {
    asm volatile("fence iorw, iorw" ::: "memory");
    *PLIC_CLAIM_S = source;
}
