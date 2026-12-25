#pragma once

#include <cstdint>

#include "abi/win32.hpp"

#include <SDL3/SDL_events.h>

namespace nfs::win32 {

struct TouchDelta
{
    bool active = false;
    float deltaX = 0.0F;
    float deltaY = 0.0F;
};

/* Returns and clears the touch movement accumulated for the current frame. */
TouchDelta consumeTouchDelta();

/* Discards movement accumulated before the game moves its own cursor. */
void discardTouchDelta();

namespace touch_detail {

/* Processes one finger event; directDevice selects direct touch screens.
 * Exposed so tests can inject events without touch hardware. */
bool processTouchEvent(const SDL_Event& event, bool directDevice);

}

void setWindowProc(void* procedure);
void* windowProc();
/* Pumps SDL events on the game/GL thread on Android. Throttling is for tight
 * input-wait loops that poll without rendering. */
void pumpEvents(bool throttle = false);
void initializeUser32();
void shutdownUser32();

}

extern "C" {

std::int32_t DefWindowProcA_wrap(void* hWnd, std::int32_t message, std::int32_t wParam, std::int32_t lParam);
std::int32_t DestroyWindow_wrap(void* hWnd);
std::int32_t DispatchMessageA_wrap(void* game, void* message);
std::int32_t GetKeyboardType_wrap(std::int32_t typeFlag);
std::int32_t GetMessageA_wrap(void* message, void* hWnd, std::int32_t filterMin, std::int32_t filterMax);
std::int32_t MessageBoxA_wrap(void* hWnd, void* text, void* caption, std::int32_t type);
std::int32_t PostMessageA_wrap(void* hWnd, std::int32_t message, std::int32_t wParam, std::int32_t lParam);

}
