// The page of the "Save" screen (save_page.h). The game writes its save itself, with the routines of its own screen, and
// what they answer is what the page says. Its rules are save_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "save_page.h"

#include <algorithm>
#include <cstring>
#include <optional>
#include <utility>

#include "frontend/ie3_save.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "save_rules.h"
#include "save_store.h"

namespace game::save_page {
namespace {

using namespace native;
using namespace roster;

constexpr Screen::Where kSave = {
    .cls = 0x00F3CFF0u,
    .opening = kModule + 0x1420B0u,
    .frame = kModule + 0x07D54Cu,
    .closing = kModule + 0x141E0Cu,
    .keys = kModule + 0x07D014u,
    .touch = kModule + 0x07D80Cu,
    .size = 0x298,
    .ready = 4,
    .state = 12,
    .state_size = 1,
    .plain = ~0u, // in_plain
    .themed = true,
};
constexpr uint32_t kImage = 648; // of the screen: the address of the room where the game puts its save together

// How the screen is asked for: 0 from the field's menu, 1 by the story, which offers to save: the same, but that it opens on
// the question and not on its card alone. The title's load and the exchanges are others, with the game's screen.
constexpr uint32_t kUse = kAsked + 276, kByStory = 1;
constexpr uint32_t kDoes = 13, kCard = 1, kQuestion = 12; // of the screen, a byte: what it does

constexpr uint32_t kManager = 0x08B22958u, kBeingWritten = kManager + 0x2048; // the save's; a byte

// Of the game being played.
constexpr uint32_t kPlayer = 0x08B40F10u, kPlayFrames = 0x08B40F38u, kChapter = 0x08B40F66u;
constexpr uint32_t kField = 0x08B1E260u; // -> who is on it: four numbers at +40, how many at +56, 24 characters from +64
constexpr uint32_t kCharacters = 24, kCharacter = 212, kCharacterNumber = 92, kCharacterUid = 32;

// What the game keeps in memory of its save, since the title or the last time it was written; zeros: there is none.
constexpr uint32_t kSummary = 0x08B41C74u;
constexpr uint32_t kSavedFrames = 0x10, kSavedChapter = 0x14, kSavedLevel = 0x15, kSavedMembers = 0x17, kSavedPlayer = 0x1C,
                   kSavedTeam = 0x34, kSavedFaces = 0x60;
constexpr uint32_t kNameSize = 24;

namespace code {
constexpr uint32_t kWrite = kModule + 0x02EA4Cu; // (manager, room): 0 started, less an error
constexpr uint32_t kPoll = kModule + 0x15F13Cu;  // (manager): 1 not yet, 0 done, less an error
constexpr uint32_t kLevel = kModule + 0x189F18u, kMembers = kModule + 0x183980u; // (the team, side), as the save has them
constexpr uint32_t kAfterSaving = kModule + 0x15F248u; // (screen): 0, or it goes elsewhere than back to the menu
constexpr uint32_t kBack = kModule + 0x07CE90u;        // (screen)
} // namespace code

std::string text_at(uint32_t at, uint32_t most) { return frontend::ie3_save::decode_ie3_text(mem::ptr(at), most); }

bool any_save() { return memory.u32(kSummary + kSavedFrames) || memory.u8(kSummary + kSavedPlayer); }
bool another() {
    return std::strncmp(reinterpret_cast<const char *>(mem::ptr(kPlayer)), reinterpret_cast<const char *>(mem::ptr(kSummary + kSavedPlayer)), kNameSize) != 0;
}
bool further() { return any_save() && (memory.u32(kSummary + kSavedFrames) > memory.u32(kPlayFrames) || another()); }

void time_played(SaveCard &out, uint32_t frames) {
    const uint32_t minutes = frames / 3600;
    out.hours = int(minutes / 60), out.minutes = int(minutes % 60);
}

class SaveScreen final : public PageScreen<SaveView> {
public:
    SaveScreen() : PageScreen(kSave) {}

private:
    bool wanted(uint32_t) const override { return !memory.u8(kUse) || (by_story() && look()); } // the story's in the themes alone
    bool stays(uint32_t) const override { return !by_story() || look(); }
    bool in_plain(uint32_t screen) const override {
        const uint32_t does = memory.u8(screen + kDoes);
        return does == kCard || (by_story() && does == kQuestion);
    }
    static bool by_story() { return memory.u8(kUse) == kByStory; }

    // What the game knows of its save, from the disk: a savestate has brought the one of then, or the last one was not
    // written after all.
    static void recall() {
        if (const SaveOnDisk disk = save_on_disk(); disk.known) std::memcpy(mem::ptr(kSummary), disk.summary, sizeof disk.summary);
    }

    void read(const Game &game) {
        level_ = int(game(code::kLevel, {kMatch, 0})), members_ = int(game(code::kMembers, {kMatch, 0}));
        std::fill(std::begin(walking_), std::end(walking_), uint16_t(0));
        const uint32_t field = memory.u32(kField);
        if (!field || !memory.readable(field, 64 + kCharacters * kCharacter)) return;
        const uint32_t count = std::min<uint32_t>(memory.u8(field + 56), kSaveFaces);
        for (uint32_t i = 0; i < count; i++)
            for (uint32_t k = 0; k < kCharacters; k++) {
                const uint32_t who = field + 64 + k * kCharacter;
                if (memory.u32(who + kCharacterNumber) != memory.u32(field + 40 + 4 * i)) continue;
                walking_[i] = memory.u16(who + kCharacterUid);
                break;
            }
    }

    void write(const Game &game, uint32_t screen) {
        if (!page_.started) {
            if (memory.u8(kBeingWritten)) { // another one is being written: after it
                game(code::kPoll, {kManager});
                return;
            }
            std::memcpy(before_, mem::ptr(kSummary), sizeof before_);
            save::answered(page_, int32_t(game(code::kWrite, {kManager, memory.u32(screen + kImage)})), true);
        } else {
            save::answered(page_, int32_t(game(code::kPoll, {kManager})), false, save_on_disk().failed);
        }
        if (page_.step == SaveStep::Writing) return;
        if (page_.step == SaveStep::Failed) std::memcpy(mem::ptr(kSummary), before_, sizeof before_); // when the disk is not known
        recall();
        sound(game, uint32_t(page_.step == SaveStep::Saved ? save::kSoundSaved : save::kSoundNo));
    }

    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        if (news != News::None) {
            page_ = {};
            leaving_ = 0;
            if (news == News::Opened) frames_ = 0;
            recall();
            read(game);
        }
        frames_ = std::min(frames_ + 1, 100);
        page_.waited = std::min(page_.waited + 1, 1000);
        if (leaving_) {
            if (--leaving_) return;
            if (page_.step != SaveStep::Saved || !game(code::kAfterSaving, {screen})) game(code::kBack, {screen});
        } else if (page_.step == SaveStep::Writing) {
            write(game, screen);
        } else if (frames_ >= (by_story() ? save::kReadFrames : kFadeFrames)) { // a button that hurried the words does not answer
            const save::Result r = in.area >= 0 ? save::click(page_, in.area, further()) : save::press(page_, in.pressed, further());
            sound(game, uint32_t(r.sound));
            if (r.leave) leaving_ = kFadeFrames;
        }
    }

    void describe(SaveView &v) override;
    void closed() override { forget_portraits(); }

    save::Page page_;
    int frames_ = 0, leaving_ = 0;
    int level_ = 0, members_ = 0;
    uint8_t before_[sizeof SaveOnDisk::summary] = {}; // the summary before the save under way
    uint16_t walking_[kSaveFaces] = {};
} screen;

void SaveScreen::describe(SaveView &v) {
    v = {};
    v.ready = true;
    v.dark = darkness(frames_, leaving_);
    v.step = page_.step;
    const Shirt worn = shirt(memory);
    int unpacked = 0; // faces drawn for the first time: a few in each picture
    const auto face = [&](uint32_t uid, TeamPlayer &out) {
        const std::optional<Person> about = uid ? person(memory, entry_of(memory, uid)) : std::nullopt;
        if (!about) return;
        out.uid = about->uid;
        out.position = about->position, out.element = about->element;
        Portrait drawn;
        unpacked += portrait(memory, *about, worn, unpacked < 3, drawn);
        out.picture_id = drawn.id;
        out.picture = std::move(drawn.picture);
    };
    const uint32_t frames = memory.u32(kPlayFrames);
    v.now.player = text_at(kPlayer, kNameSize), v.now.team = team_name(memory);
    v.now.chapter = memory.u8(kChapter), v.now.level = level_, v.now.members = members_;
    time_played(v.now, frames);
    for (int i = 0; i < kSaveFaces; i++) face(walking_[i], v.now.faces[i]);
    v.any = any_save();
    if (!v.any) return;
    const uint32_t saved = memory.u32(kSummary + kSavedFrames);
    v.last.player = text_at(kSummary + kSavedPlayer, kNameSize), v.last.team = text_at(kSummary + kSavedTeam, kNameSize - 1);
    for (SaveCard *const card : {&v.now, &v.last})
        if (card->team.find_first_not_of('?') == std::string::npos) card->team.clear(); // "???": not chosen yet
    v.last.chapter = memory.u8(kSummary + kSavedChapter), v.last.level = memory.u8(kSummary + kSavedLevel);
    v.last.members = memory.u8(kSummary + kSavedMembers);
    time_played(v.last, saved);
    for (uint32_t i = 0; i < uint32_t(kSaveFaces); i++) face(memory.u16(kSummary + kSavedFaces + 2 * i), v.last.faces[i]);
    v.other = another();
    v.since = saved > frames ? -1 : int((frames - saved) / 3600);
}

} // namespace

void install() { screen.install(); }
bool shown(SaveView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::save_page
