#pragma once
// The street lamps of the places where the weather knows the scenery (weather_volume.h), and the light they give: on
// the ground, in the mist and on the drops. Only numbers here, without the game (test_weather_volume).
#include "daylight.h"
#include "relief.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <string_view>

namespace pica::weather {

// The glass of a lamp, in the world. `side`: the same again on both sides of it, on one post.
struct Lamp {
    float x, y, z, side = 0;
};
inline constexpr size_t kMostLamps = 8;
// Read on the scenery's own shapes, in the running game.
inline std::span<const Lamp> lamps_of(std::string_view map) {
    static constexpr Lamp federation[] = {{0, 2.95f, .37f, .61f}, {0, 2.95f, 4.41f, .61f}};
    static constexpr Lamp station[] = {{-8, 3.2f, -23.65f}, {8.3f, 3.2f, -23.65f}, {4.13f, 3.2f, -.43f}, {-4, 3.35f, 5.1f}};
    static_assert(std::size(federation) <= kMostLamps && std::size(station) <= kMostLamps);
    if (map == "mr20b05") return federation;
    if (map == "mr02b07") return station;
    return {};
}
inline constexpr daylight::Tint kLampLight{1, .80f, .48f};

struct Lamplight {
    std::span<const Lamp> lamps;
    float on = 0; // 0 to 1
    bool lit() const { return on > 0 && !lamps.empty(); }
    // They come on as the light goes: all of it at night, half under the clouds of a storm.
    static float needed(daylight::Tint left) {
        const float t = std::clamp((.90f - (.3f * left.r + .5f * left.g + .2f * left.b)) / .26f, 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    }
    // What reaches a point of the air, 0 to about 1.
    float at(float x, float y, float z) const {
        float sum = 0;
        for (const Lamp &l : lamps) sum += fall(length(x - l.x, y - l.y, z - l.z), 4);
        return on * std::min(sum, 1.2f);
    }
    static constexpr float kReach = 8;
    static float fall(float far, float soft) {
        const float left = std::max(0.0f, 1 - far / kReach);
        return left * left / (1 + far * far / soft);
    }
};

} // namespace pica::weather
