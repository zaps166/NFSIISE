#pragma once

#include <cstdint>

extern "C" {

std::int32_t startTimer();
std::int32_t stopTimer();

}

namespace nfs::game {

/* Stops the SDL timer without waking guest waiters; used during shutdown. */
void shutdownTimer();

}
