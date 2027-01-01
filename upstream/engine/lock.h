// The lock between the game, sound and physics threads. On the Vita std::mutex can throw std::system_error when two
// native threads (not made by its C++ library) meet at it, which ends the program: our own there.
#pragma once
#ifdef __vita__
#include "vita_lock.h"
namespace obf { using Lock = VitaSharedLock; }
#else
#include <mutex>
namespace obf { using Lock = std::mutex; }
#endif
