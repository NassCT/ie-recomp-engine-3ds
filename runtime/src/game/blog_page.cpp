// The page of the club's blog (blog_page.h). Its rules are blog_rules.h, the same as in the DS games' engine.
//
// What the game's screen does was read in its code and checked on it: docs/NATIVE-PAGES.md.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#include "blog_page.h"

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "blog_rules.h"
#include "cartridge_files.h"
#include "native_page.h"
#include "portrait.h"
#include "roster.h"
#include "units.h"

namespace game::blog_page {
namespace {

using namespace native;
using namespace roster;

constexpr uint32_t kReading = 9, kLeaving = 10; // two of its states
constexpr Screen::Where kBlog = {
    .cls = 0x00F3EE54u,
    .opening = kModule + 0x1A1B9Cu,
    .frame = kModule + 0x1A2300u,
    .closing = kModule + 0x1A28ACu,
    .keys = kModule + 0x1A1B6Cu,
    .touch = kModule + 0x1A2A7Cu,
    .size = 0x4C,
    .ready = 8,
    .others = 1u << kReading,
    .state = 0x34,
    .plain = ~0u,
    .themed = true,
};
constexpr uint32_t kState = 0x34, kGamePage = 0x3C; // of the screen; its own list has four posts a page
constexpr uint32_t kFadeOut = kModule + 0x18BE10u;  // (frames)

// The posts the story has given, four bytes each: a number (0: none), what is known of it, whom it is about.
constexpr uint32_t kPosts = 0x08B380A8u, kMostPosts = 188;
constexpr uint8_t kFresh = 1, kCommented = 2;

// The lines of the two files: who writes, their shirt, their expression, then the texts.
constexpr const char *kPostFile = "script/blogpost.dat", *kCommentFile = "script/blogres.dat";
constexpr size_t kPostLine = 0x24E, kPostTitle = 8, kPostText = 0x4A, kPostComment = 0x24C, kCommentLine = 0x10A, kCommentText = 8;
constexpr uint32_t kItems = 0x400;

struct Post {
    uint32_t at = 0; // in the game's memory
    uint8_t number = 0, is = 0;
    uint16_t about = 0;
};
const uint8_t *line_of(const char *file, size_t size, uint32_t number) { // from 1
    const std::vector<uint8_t> &f = translated_file(file);
    return number && number * size <= f.size() ? &f[(number - 1) * size] : nullptr;
}
std::vector<Post> posts() {
    std::vector<Post> out;
    for (uint32_t i = 0; i < kMostPosts; i++) {
        const uint32_t at = kPosts + 4 * i;
        if (const uint8_t number = memory.u8(at); line_of(kPostFile, kPostLine, number)) out.push_back({at, number, memory.u8(at + 1), memory.u16(at + 2)});
    }
    return out;
}
std::vector<uint8_t> fresh(const std::vector<Post> &all) {
    std::vector<uint8_t> out;
    for (const Post &p : all) out.push_back(p.is & kFresh);
    return out;
}
std::string post_text(const Post &post, size_t from, size_t size) {
    return file_text(translated_file(kPostFile), (post.number - 1u) * kPostLine + from, size);
}

void replace_all(std::string &text, const char *what, const char *by) {
    const std::string from = what, to = by;
    for (size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}
// A line of the page never starts with a point or a mark: they stay with the word before.
std::string bound(std::string text) {
    while (text.find("  ") != std::string::npos) replace_all(text, "  ", " "); // a line that ended with a space
    replace_all(text, "...", "\xE2\x80\xA6");
    for (const char *mark : {"!", "?", ":", ";", "\xE2\x80\xA6"}) replace_all(text, (std::string(" ") + mark).c_str(), (std::string("\xC2\xA0") + mark).c_str());
    return text;
}

// The text, its "%s" being whom it is about: an item in the two posts that speak of one, else a player, the second time by
// their nickname.
std::string words(const Post &post) {
    std::string name[2];
    if (post.number == 8 || post.number == 10) {
        for (uint32_t i = 1; post.about && i < kItems && name[0].empty(); i++)
            if (const auto it = item(memory, i); it && it->tag == post.about) name[0] = name[1] = item_name(i);
    } else if (Unit who; find_unit(post.about & 0xFFF, who)) {
        name[0] = who.name, name[1] = who.nickname;
    }
    std::string out = post_text(post, kPostText, kPostComment - kPostText);
    size_t from = 0;
    for (int i = 0; (from = out.find("%s", from)) != std::string::npos; i ^= 1) {
        out.replace(from, 2, name[i]);
        from += name[i].size();
    }
    return bound(std::move(out));
}

// Who writes, from the start of a line of either file.
struct Writer {
    Unit unit;
    Shirt shirt;
};
Writer writer(const uint8_t *line) {
    Writer out;
    find_unit(le16(line), out.unit);
    out.shirt = {le16(line + 2), true};
    out.unit.person.expression = line[4];
    out.unit.person.girl = out.unit.person.keeps_goal = false; // the line of the shirt is already the right one
    return out;
}

class BlogScreen final : public PageScreen<BlogView> {
public:
    BlogScreen() : PageScreen(kBlog) {}

private:
    void frame(const Game &game, uint32_t screen, News news, const Input &in) override {
        posts_ = posts();
        const std::vector<uint8_t> unread = fresh(posts_);
        if (news != News::None) {
            page_ = {};
            leaving_ = 0, left_ = false, words_of_ = {};
            if (news == News::Opened) frames_ = 0;
            const int first = blog::next_fresh(unread, -1);
            page_.at.line = int16_t(first >= 0 ? first : int(posts_.size()) - 1); // the first one to read, else the latest
        }
        const int count = int(posts_.size());
        blog::keep_in_range(page_, count);
        frames_ = std::min(frames_ + 1, 100);
        if (leaving_) {
            if (leaving_ > 1) leaving_--;
            else left_ = true; // black, until the game's screen closes
        } else if (frames_ >= kFadeFrames) {
            const list::Result r = in.area >= 0 ? blog::click(page_, unread, in.area) : blog::press(page_, unread, in.pressed, in.repeated);
            sound(game, uint32_t(r.sound));
            blog::keep_in_range(page_, count);
            if (r.leave) { // as its list does
                write16(screen + kGamePage, uint32_t(page_.at.line / 4)), write16(screen + kGamePage + 2, 0);
                game(kFadeOut, {kFadeFrames});
                write16(screen + kState, kLeaving), write16(screen + kState + 2, 0);
                leaving_ = kFadeFrames;
            } else if (count) { // what is under the cursor is read
                const Post &post = posts_[size_t(page_.at.line)];
                if (post.is & kFresh) write8(post.at + 1, post.is & ~kFresh);
            }
        }
        if (!count) return;
        const Post &post = posts_[size_t(page_.at.line)];
        if (post.at == words_of_.at && post.number == words_of_.number && post.about == words_of_.about) return;
        words_of_ = post, words_ = words(post);
    }

    void describe(BlogView &v) override;
    void closed() override { forget_portraits(); }

    blog::Page page_;
    std::vector<Post> posts_; // before the last button: the mark it took away shows once more
    Post words_of_;
    std::string words_; // of the post under the cursor
    int frames_ = 0, leaving_ = 0;
    bool left_ = false;
} screen;

void BlogScreen::describe(BlogView &v) {
    v = {};
    v.ready = true;
    v.dark = left_ ? 1 : darkness(frames_, leaving_);
    v.count = int(posts_.size()), v.line = page_.at.line, v.scroll = page_.at.scroll;
    v.fresh = int(std::count_if(posts_.begin(), posts_.end(), [](const Post &p) { return p.is & kFresh; }));
    if (posts_.empty()) return;

    int unpacked = 0; // faces drawn for the first time: a few in each picture, so that scrolling never waits
    const auto show = [&](const uint8_t *line, TeamPlayer &out) {
        const Writer who = writer(line);
        unpacked += show_unit(memory, who.unit, who.shirt, unpacked < 3, out);
    };
    const Post &post = posts_[size_t(v.line)];
    const uint8_t *const line = line_of(kPostFile, kPostLine, post.number);
    v.title = post_text(post, kPostTitle, kPostText - kPostTitle), v.text = words_;
    show(line, v.author);
    const uint32_t comment = le16(line + kPostComment);
    if (const uint8_t *const said = post.is & kCommented ? line_of(kCommentFile, kCommentLine, comment) : nullptr) {
        v.comment = bound(file_text(translated_file(kCommentFile), (comment - 1) * kCommentLine + kCommentText, kCommentLine - kCommentText));
        show(said, v.reader);
    }
    for (int i = 0; i < kBlogLines && v.scroll + i < v.count; i++) {
        const Post &p = posts_[size_t(v.scroll + i)];
        v.shown[i].title = post_text(p, kPostTitle, kPostText - kPostTitle);
        v.shown[i].fresh = p.is & kFresh;
        show(line_of(kPostFile, kPostLine, p.number), v.shown[i].who);
    }
}

} // namespace

void install() { screen.install(); }
bool shown(BlogView &out) { return screen.shown(out); }
void press(int area) { screen.press(area); }

} // namespace game::blog_page
