#pragma once

#include "mm/user_address_space/user_address_space.h"

inline bool same_user_memory(const UserMemory& left, const UserMemory& right) {
    if (left.root != right.root || left.page_count != right.page_count) {
        return false;
    }
    for (size_t i = 0; i < USER_MEMORY_MAX_PAGE; ++i) {
        if (left.pages[i].virtual_address != right.pages[i].virtual_address ||
            left.pages[i].physical_page != right.pages[i].physical_page) {
            return false;
        }
    }
    return true;
}
