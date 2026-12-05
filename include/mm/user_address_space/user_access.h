#ifndef TINYOS_USER_ACCESS_H
#define TINYOS_USER_ACCESS_H

#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/vm.h"

#ifdef __cplusplus
extern "C" {
#endif
int user_copy_from(
    const Sv39PageTable* root,
    void* destination, //读写缓存区
    uintptr_t source_address, //用户虚地址
    size_t length
);

int user_copy_to(
    const Sv39PageTable* root,
    uintptr_t destination_address,
    const void* source,
    size_t length
);
#ifdef __cplusplus
}
#endif
#endif
