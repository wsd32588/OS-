#include "drivers/uart.h"

#define UART0_BASE 0x10000000UL
#define UART_THR_OFFSET 0
#define UART_LSR_OFFSET 5
#define UART_LSR_THRE (1U << 5)
#define UART_RBR_OFFSET 0
#define UART_LSR_DR (1U << 0)
#define UART_IER_OFFSET 1
#define UART_LCR_OFFSET 3
#define UART_LCR_DLAB  (1U << 7)
#define UART_IER_RDI   (1U << 0)

void uart_putchar(char ch) {
    volatile unsigned char *uart =
        (volatile unsigned char *)UART0_BASE;

    while ((uart[UART_LSR_OFFSET] &
            UART_LSR_THRE) == 0) {
    }

    uart[UART_THR_OFFSET] = (unsigned char)ch;
}

void uart_puts (const char* str) {
    while (*str != '\0') {
        uart_putchar(*str++);
    }
}

void uart_put_hex(unsigned long value) {
    static const char hex[] = "0123456789abcdef";

    uart_puts("0x");

    for (int shift = 60; shift >= 0; shift -= 4) {
        unsigned long digit = (value >> shift) & 0xf;
        uart_putchar(hex[digit]);
    }
}


int uart_try_getchar(void) {
    volatile unsigned char* uart =
        (volatile unsigned char*)UART0_BASE;

    if ((uart[UART_LSR_OFFSET] & UART_LSR_DR) == 0) {
        return -1;
    }

    return (int)uart[UART_RBR_OFFSET];
}

void uart_enable_rx_interrupt(void) {
    volatile unsigned char* uart =
        (volatile unsigned char*)UART0_BASE;

    // QEMU reset 后 DLAB=0；保留其他线路格式位。
    const unsigned char lcr = uart[UART_LCR_OFFSET];
    if ((lcr & UART_LCR_DLAB) != 0) {
        uart[UART_LCR_OFFSET] =
            (unsigned char)(lcr & ~UART_LCR_DLAB);
    }

    // 只增加 RDI，不覆盖其他 IER 位。
    uart[UART_IER_OFFSET] =
        (unsigned char)(uart[UART_IER_OFFSET] | UART_IER_RDI);
}
