// The page of the help (help_page.h). Its rules are help_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "help_page.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cartridge_files.h"
#include "control_words.h"
#include "help_rules.h"
#include "native_page.h"
#include "video/internal.h"

namespace game::help_page {
namespace {

using namespace native;

constexpr Screen::Where kHelp = {
    .cls = 0x00F40AF8u,
    .opening = kModule + 0x229790u,
    .frame = kModule + 0x2297F8u,
    .closing = kModule + 0x229B6Cu,
    .keys = kModule + 0x229634u,
    .touch = kModule + 0x229B70u,
    .size = 0x388,
    .ready = 4,
    .state = 0x34,
    .plain = ~0u,
};
constexpr uint32_t kState = 0x34, kLeaving = 5;
constexpr uint32_t kFadeOut = kModule + 0x18BE10u; // (frames)
constexpr uint32_t kOtherLeaves = 0x08B5DF20u + 4; // the other screen, which shows the picture, goes too

// Its subjects, out of logic/SystemMenuOrder.dat, once it is open: how many, then 16 bytes each: whether the story gave it,
// the names of its pictures, its button (from 1, from 0x10 in the second tab), how many pictures.
constexpr uint32_t kCount = 0x360, kSubjects = 0x364, kSubject = 16, kSecondTab = 0x10;

// The names of the subjects, which the cartridge has in pictures only: by the first picture of each.
constexpr std::pair<std::string_view, const char *> kNames[] = {
    {"tt80", "First steps"}, {"tt10", "Passes"}, {"tt12", "Attack"}, {"tt27", "Match 1"}, {"tt33", "Match 2"}, {"tt16", "Abilities"},
    {"tt91", "Burning phase"}, {"tt30", "Techniques"}, {"tt93", "Hidden talent"}, {"tt50", "Elements"}, {"tt88", "The T sign"},
    {"tt24", "Advantage"}, {"tt11", "Chain shots"}, {"tt87", "Blocks"}, {"tt85", "Special tactics"},
    {"tt90", "Recovery"}, {"tt60", "Multiplayer"}, {"tt63", "Downloads"}, {"tt19", "Recruiting"}, {"tt58", "Tournament"},
    {"tt42", "Connections"}, {"tt43", "Transfers"}, {"tt69", "Link +"}, {"tt96", "Line-ups"}, {"tt44", "Friendly matches"},
    {"tt45", "Training"}, {"tt46", "Training centre"}, {"tt66", "Last notebook"}, {"tt74", "After the story"},
};
constexpr std::string_view kElements = "tt51"; // what each element beats

struct Subject {
    bool known = false;
    std::vector<std::string> pictures;
};

std::string name_at(uint32_t at) {
    std::string out;
    for (uint32_t i = 0; i < 8 && memory.readable(at + i, 1) && memory.u8(at + i); i++) out += char(memory.u8(at + i));
    return out;
}

// A picture of the cartridge: a texture of 512 x 256 in a pack of one file, the screen's 320 x 240 at its top left.
struct Card {
    static constexpr int kWidth = 320, kHeight = 240, kScale = 3; // ours is drawn that much finer
    std::string name;
    pica::Texture texture; // its bytes are the kept file's
    uint64_t hash = 0;
    std::shared_ptr<const control_words::Image> with_controls; // what `picture` was made of; none: the original
    uint32_t id = 0;
    TeamPicture picture;
    int scale = 1, waited = 0;
};

bool read_card(const std::string &name, Card &out) {
    out = {};
    out.name = name;
    const std::vector<uint8_t> &file = translated_file(("a_data_replace/help_b/data/ie03o_" + name + ".arc").c_str());
    static constexpr uint8_t kMark[4] = {'C', 'T', 'P', 'K'};
    const auto start = std::search(file.begin(), file.end(), std::begin(kMark), std::end(kMark));
    if (file.end() - start < 0x40) return false;
    const uint8_t *const head = &*start;
    const size_t left = size_t(file.end() - start), at = size_t(le32(head + 8)) + le32(head + 0x28);
    pica::Texture t;
    t.bytes = le32(head + 0x24), t.format = le32(head + 0x2C), t.width = le16(head + 0x30), t.height = le16(head + 0x32);
    const uint32_t pixel = t.format == 0 ? 4 : t.format == 1 ? 3 : t.format <= 4 ? 2 : 0; // the formats of whole bytes: all there are here
    if (!pixel || t.width < Card::kWidth || t.width > 1024 || t.height < Card::kHeight || t.height > 1024 || (t.width | t.height) % 8) return false;
    if (t.bytes != t.width * t.height * pixel || at > left || t.bytes > left - at) return false;
    t.data = head + at;
    out.hash = pica::hash_bytes(t.data, t.bytes);
    out.texture = t;
    return true;
}

// The picture as it is to be shown now: with the player's controls when they are not the console's.
void draw_card(Card &card) {
    const pica::Texture &t = card.texture;
    if (!t.data) return;
    const auto ours = control_words::drawn(card.hash, t.width, t.height, Card::kScale, false, [&](uint8_t *rgba) { pica::decode_texture(t, rgba); });
    if (card.picture && ours == card.with_controls) return;
    // Ours is made in a frame or two: nothing shows meanwhile, not the console's controls.
    if (control_words::Words words; !ours && !card.picture && !control_words::spots(card.hash).empty() &&
                                    control_words::words(control_words::Language::English, words) && card.waited++ < 30)
        return;
    card.with_controls = ours;
    std::vector<uint8_t> original;
    if (!ours) {
        original.resize(size_t(t.width) * t.height * 4);
        pica::decode_texture(t, original.data());
    }
    const uint8_t *const from = ours ? ours->rgba.data() : original.data();
    card.scale = ours ? Card::kScale : 1;
    const size_t row = size_t(t.width) * size_t(card.scale) * 4, w = size_t(Card::kWidth * card.scale), h = size_t(Card::kHeight * card.scale);
    std::vector<uint32_t> picture(w * h);
    for (size_t y = 0; y < h; y++) std::memcpy(&picture[y * w], from + y * row, w * 4);
    static uint32_t made = 0;
    card.id = 0x40000000u | (++made & 0xFFFFFFu); // apart from the faces'
    card.picture = std::make_shared<const std::vector<uint32_t>>(std::move(picture));
}

class HelpScreen final : public PageScreen<HelpView> {
public:
    HelpScreen() : PageScreen(kHelp) {}

private:
    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        read(screen);
        if (news != News::None) leaving_ = 0, left_ = false;
        if (news == News::Opened) frames_ = 0, page_ = {};
        help::keep_in_range(page_, tabs_);
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ > 1) leaving_--;
            else left_ = true; // black, until the game's screen closes
            return;
        }
        if (frames_ < kFadeFrames) return;
        const list::Result r = help::act(page_, tabs_, in.pressed, in.repeated, in.area);
        sound(game, uint32_t(r.sound));
        if (!r.leave) return;
        game(kFadeOut, {kFadeFrames}); // as its own button does
        write16(kOtherLeaves, 1), write16(kOtherLeaves + 2, 0);
        write16(screen + kState, kLeaving), write16(screen + kState + 2, 0);
        leaving_ = kFadeFrames;
    }

    void read(uint32_t screen) {
        for (int t = 0; t < kHelpTabs; t++) subjects_[t].clear(), tabs_[t].clear();
        const uint32_t count = memory.u8(screen + kCount), from = memory.u32(screen + kSubjects);
        for (uint32_t i = 0; i < count; i++) {
            const uint32_t at = from + i * kSubject;
            if (!from || !memory.readable(at, kSubject)) return;
            const uint32_t names = memory.u32(at + 4), pictures = std::min<uint32_t>(memory.u8(at + 9), 16);
            const int tab = memory.u8(at + 8) >= kSecondTab;
            Subject s;
            s.known = memory.u32(at) != 0;
            for (uint32_t k = 0; k < pictures && memory.readable(names + 4 * k, 4); k++) s.pictures.push_back(name_at(memory.u32(names + 4 * k)));
            if (s.pictures.empty() || subjects_[tab].size() >= kHelpSubjects) continue;
            tabs_[tab].push_back({s.known, int(s.pictures.size())});
            subjects_[tab].push_back(std::move(s));
        }
    }

    void describe(HelpView &v) override;
    void closed() override { card_ = {}; }

    help::Page page_;
    help::Tabs tabs_;
    std::vector<Subject> subjects_[kHelpTabs];
    Card card_; // the one shown
    int frames_ = 0, leaving_ = 0;
    bool left_ = false;
} screen;

void HelpScreen::describe(HelpView &v) {
    v = {};
    v.ready = true;
    v.dark = left_ ? 1 : darkness(frames_, leaving_);
    const std::vector<Subject> &tab = subjects_[page_.tab];
    v.tab = page_.tab, v.subject = page_.line[page_.tab], v.count = int(tab.size());
    for (size_t i = 0; i < tab.size(); i++) {
        v.known[i] = tab[i].known;
        for (const auto &[picture, name] : kNames)
            if (tab[i].pictures[0] == picture) v.name[i] = name;
    }
    if (tab.empty() || !v.known[v.subject]) return;
    const Subject &s = tab[size_t(v.subject)];
    v.page = page_.page, v.pages = int(s.pictures.size());
    const std::string &name = s.pictures[size_t(page_.page)];
    v.wheel = name == kElements;
    if (v.wheel) return;
    if (card_.name != name) read_card(name, card_);
    draw_card(card_);
    v.picture_id = card_.id, v.picture = card_.picture;
    v.width = Card::kWidth * card_.scale, v.height = Card::kHeight * card_.scale;
}

} // namespace

void install() { screen.install(); }
bool shown(HelpView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::help_page
