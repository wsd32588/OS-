#ifndef TINYOS_CONSOLE_IRQ_H
#define TINYOS_CONSOLE_IRQ_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool console_enqueue_irq_byte(unsigned char byte);

#ifdef __cplusplus
}
#endif

#endif
