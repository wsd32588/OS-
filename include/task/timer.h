#ifndef TINYOS_TIMER_H
#define TINYOS_TIMER_H

#include <stdint.h>

// 目标 QEMU virt 平台的 time CSR 频率。
#define TINYOS_TIMEBASE_HZ UINT64_C(10000000)

#ifdef __cplusplus
extern "C" {
#endif

void timer_init(void);
void timer_set_next(void);
void timer_stop(void);
uint64_t timer_read_time(void);

#ifdef __cplusplus
}
#endif

#endif
