#pragma once

namespace nfs::game {

constexpr float WIDESCREEN_MAX_ASPECT = 1.9F;

/* Aspect used for the experimental widescreen mode, clamped to 1.9:1. */
float widescreenEffectiveAspect(float windowWidth, float windowHeight);

/* Horizontal projection factor that keeps square pixels when a game frame
 * rendered in a 4:3 logical space is stretched to the effective widescreen
 * aspect. */
float widescreenProjectionScale(float windowWidth, float windowHeight);

}
