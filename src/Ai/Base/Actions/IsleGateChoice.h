/*
 * This file is part of the mod-playerbots module for AzerothCore. See AUTHORS file for Copyright
 * information; released under GNU GPL v2 license, redistribute/modify under version 2 of the License,
 * or (at your option) any later version.
 */

#ifndef PLAYERBOTS_ISLE_GATE_CHOICE_H
#define PLAYERBOTS_ISLE_GATE_CHOICE_H

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

// Each team shares one target. Index zero is the front gate.
class IsleGateChoice
{
public:
    struct Gate
    {
        float Health = 100.0f;
        unsigned Defenders = 0;
        bool InRange = false;
        bool Available = false;
    };

    using Gates = std::array<Gate, 3>;

    std::optional<std::size_t> Select(Gates const& gates, std::uint32_t now)
    {
        constexpr std::uint32_t commitment = 30000;
        constexpr std::uint32_t noDamage = 45000;
        constexpr std::uint32_t noArrival = 120000;
        constexpr std::uint32_t retryDelay = 90000;
        constexpr float changeCost = 8.0f;

        bool const current = _target && gates[*_target].Available;
        if (current)
        {
            Gate const& gate = gates[*_target];
            if (gate.Health < _health)
            {
                _health = gate.Health;
                _lastDamage = now;
            }

            // Start the damage timeout only after a weapon reaches the gate.
            if (gate.InRange && !_inRange)
                _lastDamage = now;
            _inRange = gate.InRange;
            bool const stalled = _inRange ? now - _lastDamage >= noDamage : now - _lastDamage >= noArrival;
            if (stalled)
                _avoidUntil[*_target] = now + retryDelay;
            else if (now - _selected < commitment)
                return _target;
        }

        std::optional<std::size_t> best;
        float bestScore = 0.0f;
        for (std::size_t i = 0; i < gates.size(); ++i)
        {
            if (!gates[i].Available)
                continue;

            // Prefer a short route and preserve damage already dealt. Avoid a stalled gate if another exists.
            float const detour = i ? 14.0f : 0.0f;
            float const defence = 3.0f * std::min(gates[i].Defenders, 10u);
            float const change = current && *_target != i ? changeCost : 0.0f;
            float const delay = now < _avoidUntil[i] ? 200.0f : 0.0f;
            float const score = gates[i].Health + detour + defence + change + delay;
            if (!best || score < bestScore)
            {
                best = i;
                bestScore = score;
            }
        }

        if (best && best != _target)
        {
            _health = gates[*best].Health;
            _selected = _lastDamage = now;
            _inRange = gates[*best].InRange;
        }
        _target = best;
        return best;
    }

private:
    std::optional<std::size_t> _target;
    std::array<std::uint32_t, 3> _avoidUntil{};
    std::uint32_t _selected = 0;
    std::uint32_t _lastDamage = 0;
    float _health = 100.0f;
    bool _inRange = false;
};

#endif
