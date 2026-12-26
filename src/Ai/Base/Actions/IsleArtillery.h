/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_ISLE_ARTILLERY_H
#define PLAYERBOTS_ISLE_ARTILLERY_H

#include <cmath>
#include <numbers>
#include <optional>

namespace IsleArtillery
{
struct Limits
{
    float Right;
    float Left;
    float MinimumPitch;
    float MaximumPitch;
    float Range;
    float Speed;
};

inline std::optional<float> Aim(Limits const& limits, float rotation, float horizontal, float height, float gravity)
{
    float const yaw = std::remainder(rotation, 2.0f * std::numbers::pi_v<float>);
    if (!(yaw >= -limits.Right && yaw <= limits.Left && horizontal >= 1.0f && horizontal <= limits.Range &&
          limits.Speed > 0.0f && gravity > 0.0f))
        return std::nullopt;

    // Use the low arc. The vehicle limits apply relative to the barrel's home orientation.
    float const speedSquared = limits.Speed * limits.Speed;
    float const discriminant =
        speedSquared * speedSquared - gravity * (gravity * horizontal * horizontal + 2.0f * height * speedSquared);
    if (!(discriminant >= 0.0f))
        return std::nullopt;

    float const pitch = std::atan2(speedSquared - std::sqrt(discriminant), gravity * horizontal);
    if (pitch >= limits.MinimumPitch && pitch <= limits.MaximumPitch)
        return pitch;

    return std::nullopt;
}
}  // namespace IsleArtillery

#endif
