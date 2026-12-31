#pragma once
// The street lamps of the places where the weather knows the scenery (weather_volume.h), and the light they give: on
// the ground, in the mist and on the drops. Only numbers here, without the game (test_weather_volume).
#include "daylight.h"
#include "relief.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>

namespace pica::weather {

// The glass of a lamp, in the world. A post may carry several: two, `side` and `deep` away on each side of it; three,
// with one more in the middle; four, at the corners. `strength`: of the light it gives around, less for a low one.
struct Lamp {
    float x, y, z, side = 0, deep = 0;
    int heads = 1;
    float strength = 1;
    // `then(x, z, how much of the lamp it is)`
    template <class Then>
    void each(Then &&then) const {
        if (heads & 1) then(x, z, heads == 1 ? 1.0f : .55f);
        if (heads >= 2) then(x - side, z - deep, .55f), then(x + side, z + deep, .55f);
        if (heads == 4) then(x - side, z + deep, .55f), then(x + side, z - deep, .55f);
    }
};
inline constexpr size_t kMostLamps = 8, kMostHeads = 4; // lit at once
// Read on the scenery's own shapes, in the running game.
inline std::span<const Lamp> lamps_of(std::string_view map) {
    static constexpr Lamp federation[] = {{0, 2.95f, .37f, .61f, 0, 3}, {0, 2.95f, 4.41f, .61f, 0, 3}};
    static constexpr Lamp station[] = {{-8, 3.2f, -23.65f}, {8.3f, 3.2f, -23.65f}, {4.13f, 3.2f, -.43f}, {-4, 3.35f, 5.1f}};
    static constexpr Lamp tower[] = {{-1.87f, 2.7f, 9.5f}, {-1.87f, 2.45f, 23}, {-16.87f, 1.7f, 9.5f}};
    static constexpr Lamp avenue[] = {{40.6f, 4.4f, 3.66f}, {37.47f, 4.4f, -2.76f}, {34.34f, 4.4f, -9.18f}, {30.73f, 4.4f, -18.06f}, {27.6f, 4.4f, -24.47f}};
    static constexpr Lamp airport[] = {{-3.05f, 6.05f, 3.55f}, {3.05f, 6.05f, 3.55f}, {21.25f, 6.05f, 3.55f}, {27.4f, 6.05f, 3.55f},
                                       {-9.95f, -6.5f, 3.2f}, {-1.15f, -6.5f, 3.2f}, {7.85f, -6.5f, 3.2f}};
    static constexpr Lamp car_park[] = {{-11.03f, 4.1f, -1.86f}, {11.05f, 4.1f, -1.86f}, {-11.03f, 4.1f, 12.7f}, {11.05f, 4.1f, 12.7f}};
    static constexpr Lamp cape[] = {{-2.3f, .98f, -.79f, 0, 0, 1, .45f}, {2.3f, .98f, -.79f, 0, 0, 1, .45f}, {-2.3f, .98f, 4.59f, 0, 0, 1, .45f}, {2.3f, .98f, 4.59f, 0, 0, 1, .45f},
                                    {-2.3f, .98f, 9.59f, 0, 0, 1, .45f}, {2.3f, .98f, 9.59f, 0, 0, 1, .45f}, {-17.7f, .98f, -1.89f, 0, 0, 1, .45f}, {17.7f, .98f, -1.89f, 0, 0, 1, .45f},
                                    {-17.7f, .98f, 3.22f, 0, 0, 1, .45f}, {17.7f, .98f, 3.22f, 0, 0, 1, .45f}, {-32.2f, .98f, -6.44f, 0, 0, 1, .45f}, {32.2f, .98f, -6.44f, 0, 0, 1, .45f},
                                    {-32.2f, .98f, -.47f, 0, 0, 1, .45f}, {32.2f, .98f, -.47f, 0, 0, 1, .45f}, {-17.95f, 3.2f, -3.74f, .85f, 0, 2}, {-6.34f, 3.2f, -2.58f, .85f, 0, 2},
                                    {6.34f, 3.2f, -2.58f, .85f, 0, 2}, {17.95f, 3.2f, -3.74f, .85f, 0, 2}};
    static constexpr Lamp italy[] = {{-4.42f, 4.2f, 10.81f, .46f, .46f, 4}, {-22.14f, 4.2f, -13.8f, .46f, .46f, 4}};
    static constexpr Lamp argentina[] = {{-4.22f, 4.1f, 11.2f}, {-16.43f, 4.1f, 11.87f}, {-16.25f, 4.1f, -6.25f}, {-3.66f, 4.1f, -6.06f}, {1.04f, 4.1f, -1}, {10.08f, 4.1f, -.9f}};
    static constexpr Lamp brazil[] = {{-31.51f, 3.55f, -22.51f}, {-19.87f, 3.55f, -22.51f}, {-7.77f, 3.55f, -22.51f}, {1.73f, 3.55f, -22.51f},
                                      {13.96f, 3.55f, -22.51f}, {-4.72f, 3.55f, -1.77f}, {-4.72f, 3.55f, 14.34f}, {.71f, 3.55f, 23.35f}};
    if (map == "mr02b02") return tower;
    if (map == "mr02b07") return station;
    if (map == "mr02b08") return avenue;
    if (map == "mr20b01") return airport;
    if (map == "mr20b04") return car_park;
    if (map == "mr20b05") return federation;
    if (map == "mr21b02") return cape;
    if (map == "mr24b01") return italy;
    if (map == "mr25b02") return argentina;
    if (map == "mr27b01") return brazil;
    return {};
}
// Those that are the nearest to a place, in `kept`. One that stays among them keeps its number, which its triangles are
// told by from one picture to the next.
inline std::span<const Lamp> nearest(std::span<const Lamp> all, float x, float z, std::array<Lamp, kMostLamps> &kept) {
    if (all.size() <= kMostLamps) return all;
    std::array<Lamp, kMostLamps> now;
    std::partial_sort_copy(all.begin(), all.end(), now.begin(), now.end(), [&](const Lamp &a, const Lamp &b) {
        return (a.x - x) * (a.x - x) + (a.z - z) * (a.z - z) < (b.x - x) * (b.x - x) + (b.z - z) * (b.z - z);
    });
    const auto in = [](const auto &some, const Lamp &l) {
        return std::any_of(some.begin(), some.end(), [&](const Lamp &o) { return o.x == l.x && o.y == l.y && o.z == l.z; });
    };
    const auto before = kept;
    auto free = kept.begin();
    for (const Lamp &l : now) {
        if (in(before, l)) continue;
        while (in(now, *free)) free++;
        *free++ = l;
    }
    return kept;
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
        for (const Lamp &l : lamps) sum += l.strength * fall(length(x - l.x, y - l.y, z - l.z), 4);
        return on * std::min(sum, 1.2f);
    }
    static constexpr float kReach = 8;
    static float fall(float far, float soft) {
        const float left = std::max(0.0f, 1 - far / kReach);
        return left * left / (1 + far * far / soft);
    }
};

} // namespace pica::weather
