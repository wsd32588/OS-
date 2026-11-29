#ifndef TINYOS_CONSOLE_INPUT_QUEUE_HPP
#define TINYOS_CONSOLE_INPUT_QUEUE_HPP

#include <stddef.h>
#include "lib/byte_queue.hpp"

namespace tinyos::console {
using InputQueue = tinyos::ByteQueue<256>;
}

#endif