#ifndef TINYOS_ARCH_RISCV_PLIC_H
#define TINYOS_ARCH_RISCV_PLIC_H

#include <stdint.h>

enum { PLIC_UART_IRQ = 10 };

#ifdef __cplusplus
extern "C" {
#endif

void plic_enable_uart(void);
uint32_t plic_claim(void);
void plic_complete(uint32_t source);

#ifdef __cplusplus
}
#endif

#endif
