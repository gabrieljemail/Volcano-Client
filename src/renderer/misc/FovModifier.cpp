// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/camera.rs, crates/horizon-client/src/game/interface/fov.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "FovModifier.hpp"
#include <algorithm>
#include <cmath>

namespace Volcano {

float FovModifier::Target(const Player& player, float effectScale)
{
    if (player.scoping) return SPYGLASS; // Not scaled by the setting.

    float modifier = player.flying ? 1.1f : 1.0f;
    if (player.walkingSpeed != 0.0f)
    {
        modifier *= (player.movementSpeed / player.walkingSpeed + 1.0f) * 0.5f;
    }
    if (player.drawingBow)
    {
        float draw = std::min(player.useTicks / 20.0f, 1.0f);
        modifier *= 1.0f - draw * draw * 0.15f;
    }
    if (!std::isfinite(modifier)) modifier = 1.0f;
    return 1.0f + (modifier - 1.0f) * effectScale;
}

void FovModifier::Tick(float target)
{
    previous = current;
    current = std::clamp(current + (target - current) * 0.5f, MIN, MAX);
}

float FovModifier::ForDeathOrFluid(float degrees, float effectScale, float deathTicks, bool inFluid)
{
    if (deathTicks >= 0.0f)
    {
        float ticks = std::min(deathTicks, 20.0f);
        float factor = (1.0f - 500.0f / (ticks + 500.0f)) * 2.0f + 1.0f;
        degrees /= 1.0f + (factor - 1.0f) * effectScale;
    }
    if (inFluid) degrees *= 1.0f + (FLUID_FACTOR - 1.0f) * effectScale;
    return degrees;
}

} // namespace Volcano
