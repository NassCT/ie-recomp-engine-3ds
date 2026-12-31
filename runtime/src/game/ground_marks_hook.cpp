#include "ground_marks_hook.h"

#include "ground_marks.h"
#include "match_view.h"
#include "savestate.h"
#include "video/pitch_marks.h"

namespace game::ground {
namespace {

using button_play::Memory;

constexpr uint32_t kPlayManager = 0x00F3CCA4u; // the class of the matches' screen manager
constexpr uint32_t kFilm = 0x08B2D3FCu;  // the film the event scripts play, by its number; 0: none
constexpr uint32_t kBall = 0x08B442E0u;  // x, z, height (20.12); +0x48 who holds it
constexpr uint32_t kClock = 0x08B40A60u;
constexpr uint32_t kView = 0x08B1E3E4u;  // what the small screen's left and top show, whole numbers
constexpr uint32_t kTables = 0x08B3D6C0u, kCommands = 0x7D4u, kCommandSize = 36u, kCommandCount = 512u;

Ground marks;
uint32_t loads_met = 0;
bool drawn = false;

float fixed(uint32_t v) { return float(int32_t(v)) / 4096; }

// The power of the technique that has this film, its own or the one on a ball already shot.
int power_of(const Memory &m, uint32_t film) {
    if (!m.readable(kTables + kCommands, 4)) return 0;
    const uint32_t table = m.u32(kTables + kCommands);
    if (!m.readable(table, kCommandSize * kCommandCount)) return 0;
    for (uint32_t at = table; at < table + kCommandSize * kCommandCount; at += kCommandSize)
        if (m.u32(at + 0x1C) == film || m.u32(at + 0x20) == film) return m.u8(at + 6);
    return 0;
}

void show(const Marks &now, bool film, float view_x, float view_z) {
    if (!now.count && !drawn) return;
    drawn = now.count > 0;
    pica::pitch_marks::set(now, film, view_x, view_z);
}

void no_match() {
    marks.clear(), show({}, false, 0, 0);
}

} // namespace

void frame(const Memory &m, uint32_t manager) {
    if (!on.load(std::memory_order_relaxed) || !m.readable(kFilm, 4) || !m.readable(kBall, 0x4C) || !m.readable(kClock, 4) ||
        !m.readable(kView, 8) || !m.readable(manager, 0x38) || m.u32(manager) != kPlayManager)
        return no_match();
    if (const uint32_t loads = savestate::loads(); loads != loads_met) loads_met = loads, marks.clear();
    static uint32_t asked = 0;
    static int power = 0;
    Moment now;
    now.film = m.u32(kFilm);
    if (now.film != asked) asked = now.film, power = is_technique(now.film) ? power_of(m, now.film) : 0;
    now.power = power;
    now.play = !now.film && match_view::seen_from_above(m, manager);
    now.x = fixed(m.u32(kBall)), now.z = fixed(m.u32(kBall + 4));
    now.held = int32_t(m.u32(kBall + 0x48)) >= 0;
    now.clock = m.u32(kClock);
    marks.frame(now);
    if (is_technique(now.film)) return show(marks.film(), true, 0, 0);
    show(now.play ? marks.field() : Marks{}, false, float(int32_t(m.u32(kView))), float(int32_t(m.u32(kView + 4))));
}

} // namespace game::ground
