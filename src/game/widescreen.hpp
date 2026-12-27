#pragma once

namespace nfs::game {

/* Horizontal projection factor that keeps square pixels when a 4:3 logical
 * frame is mapped to the window aspect. It is 1 for 4:3 and portrait windows
 * and shrinks as the window gets wider. */
float widescreenProjectionScale(float windowWidth, float windowHeight);

/* Vertical projection factor that keeps square pixels for portrait windows.
 * It is 1 for 4:3 and wider windows and shrinks as the window gets narrower. */
float widescreenVerticalProjectionScale(float windowWidth, float windowHeight);

}
