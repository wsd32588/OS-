#ifndef TINYOS_PROCESS_BIND_HANDLE_HPP
#define TINYOS_PROCESS_BIND_HANDLE_HPP

#include "lib/resource_slots.hpp"

namespace tinyos {
struct BindTag;
using BindHandle = ResourceId<BindTag>;
}

#endif
