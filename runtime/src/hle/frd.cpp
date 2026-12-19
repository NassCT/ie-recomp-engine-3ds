// frd:u: the friends service (offline). Reports the local console profile and empty friends list;
// unknown commands are logged behind LOG_IPC ("frd:") and succeed so menus carry on cleanly.
#include "service.h"

#include "frontend/settings.h"
#include "log.h"
#include "memory.h"
#include "platform.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace hle {
namespace {

// the last translate word: the handle the game passed (an event)
uint32_t last_handle(const Request &req) {
    uint32_t translates = req.header() & 0x3F;
    uint32_t idx = req.normal_count() + translates;
    return (translates && idx < 64) ? req.in[idx] : 0;
}

uint32_t my_pid() {
    // a made-up principal id (offline console), one per console: see platform::console_id
    return uint32_t(platform::console_id() * 0x9E3779B97F4A7C15ull >> 32) | 1;
}

// SHA-1 for standard 3DS friend code checksums (PrincipalIdToFriendCode / IsValidFriendCode)
uint64_t friend_code_of(uint32_t pid) {
    uint8_t le[4] = {uint8_t(pid), uint8_t(pid >> 8), uint8_t(pid >> 16), uint8_t(pid >> 24)};
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    uint8_t block[64] = {};
    std::memcpy(block, le, 4);
    block[4] = 0x80;
    block[63] = 32; // 4 bytes = 32 bits
    auto rol = [](uint32_t v, int n) { return (v << n) | (v >> (32 - n)); };
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = uint32_t(block[i * 4]) << 24 | uint32_t(block[i * 4 + 1]) << 16 |
               uint32_t(block[i * 4 + 2]) << 8 | uint32_t(block[i * 4 + 3]);
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999u;
        else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1u;
        else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDCu;
        else f = b ^ c ^ d, k = 0xCA62C1D6u;
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d, d = c, c = rol(b, 30), b = a, a = t;
    }
    uint8_t first_byte = uint8_t((h[0] + a) >> 24);
    return uint64_t(first_byte >> 1) << 32 | pid;
}

struct Frd : Service {
    bool auth_done = false;

    Frd() : Service("frd:u") {}

    void state(state::Io &io) override { io.flag(auth_done); }

    void log_call(const Request &req, const char *what) {
        std::string args;
        for (uint32_t i = 0; i < std::min<uint32_t>(req.normal_count(), 6); i++) {
            char buf[12];
            std::snprintf(buf, sizeof buf, " %08x", req.arg(int(i)));
            args += buf;
        }
        LOG_IPC("frd: %s (%#06x)%s", what, req.id(), args.c_str());
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0032: // SetClientSdkVersion(version, process)
            req.reply(1, 0);
            break;
        case 0x0001:   // HasLoggedIn
        case 0x0002: { // IsOnline
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x0003: { // Login(event): offline
            log_call(req, "Login");
            if (auto e = kernel::get<kernel::Event>(last_handle(req))) e->signal();
            req.reply(1, 0, 0xC8A0C4A2);
            break;
        }
        case 0x0004: // Logout
            req.reply(1, 0);
            break;
        case 0x0005: { // GetMyFriendKey -> principal id, padding, friend code
            uint32_t pid = my_pid();
            auto r = req.reply(5, 0);
            r.push(pid);
            r.push(0);
            r.push64(0);
            break;
        }
        case 0x0010: { // GetMyPassword(size) -> static buffer 0: empty offline
            std::vector<char> out(std::min({req.arg(0), req.static_buffer_size(0), 0x100u}), 0);
            auto r = req.reply(1, 2);
            req.push_static_buffer(r, 0, out.data(), uint32_t(out.size()));
            break;
        }
        case 0x0023: // GetLastResponseResult
            req.reply(1, 0);
            break;
        case 0x0022: { // GetEventNotification(max count) -> count, static buffer 0: none (friends never change here)
            auto r = req.reply(3, 2);
            r.push(0);
            r.push(0);
            req.push_static_buffer(r, 0, nullptr, 0);
            break;
        }
        case 0x0027: { // ResultToErrorCode(result) -> the code a 3DS shows the player
            log_call(req, "ResultToErrorCode");
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x0030: { // GetServerTypes -> NASC environment (0: production), server types 1 and 2
            auto r = req.reply(4, 0);
            r.push(0);
            r.push(1);
            r.push(1);
            break;
        }
        case 0x0024: { // PrincipalIdToFriendCode(pid) -> friend code
            auto r = req.reply(3, 0);
            r.push64(friend_code_of(req.arg(0)));
            break;
        }
        case 0x0025: { // FriendCodeToPrincipalId(friend code) -> pid
            auto r = req.reply(2, 0);
            r.push(req.arg(0));
            break;
        }
        case 0x0026: { // IsValidFriendCode(friend code)
            uint64_t fc = uint64_t(req.arg(1)) << 32 | req.arg(0);
            auto r = req.reply(2, 0);
            r.push(fc && friend_code_of(uint32_t(fc)) == fc ? 1 : 0);
            break;
        }
        case 0x0028: { // RequestGameAuthentication: offline
            log_call(req, "RequestGameAuthentication");
            auto event = kernel::get<kernel::Event>(last_handle(req));
            auth_done = true;
            if (event) event->signal();
            req.reply(1, 0, 0xC8A0C4A2);
            break;
        }
        case 0x0029: { // GetGameAuthenticationData -> static buffer 0: zeroed offline answer
            uint8_t out[0x138] = {};
            uint32_t room = req.static_buffer_size(0);
            auto r = req.reply(1, 2, auth_done ? kernel::RESULT_OK : 0xC8A0C4A2);
            req.push_static_buffer(r, 0, out, std::min<uint32_t>(room, sizeof out));
            break;
        }
        case 0x0006: { // GetMyProfile -> region, country, area, language, platform (8 bytes)
            auto r = req.reply(3, 0);
            const ConsoleIdentity &id = console_identity();
            r.push(uint32_t(id.region) | uint32_t(id.country) << 8 | uint32_t(id.language) << 24);
            r.push(0x00000001);
            break;
        }
        case 0x0009: { // GetMyScreenName -> 11 UTF-16 units
            auto r = req.reply(7, 0);
            const std::string &setting = frontend::settings().player_name;
            const char *name = setting.empty() ? "Player" : setting.c_str();
            uint16_t units[12] = {};
            for (size_t i = 0; name[i] && i < 10; i++) units[i] = uint16_t(static_cast<uint8_t>(name[i]));
            for (int i = 0; i < 6; i++) r.push(uint32_t(units[i * 2]) | uint32_t(units[i * 2 + 1]) << 16);
            break;
        }
        case 0x000B:   // GetMyPlayingGame -> 8-byte GameDescription (zero = none)
        case 0x000C: { // GetMyFavoriteGame -> 8-byte GameDescription (zero = none)
            auto r = req.reply(3, 0);
            r.push(0);
            r.push(0);
            break;
        }
        case 0x000D: { // GetMyNcPrincipalId -> 0
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x000E: { // GetMyComment -> 17 UTF-16 chars (9 words, empty)
            auto r = req.reply(10, 0);
            for (int i = 0; i < 9; i++) r.push(0);
            break;
        }
        case 0x0011: { // GetFriendKeyList(offset, max) -> count, static buffer: none
            auto r = req.reply(2, 2);
            r.push(0);
            req.push_static_buffer(r, 0, nullptr, 0);
            break;
        }
        case 0x001D: // AttachToEventNotification(event)
        case 0x0020: // SetNotificationMask(mask)
            req.reply(1, 0);
            break;
        case 0x0021: { // GetMyPreference -> is_public, show_game_name, show_played_game
            auto r = req.reply(4, 0);
            r.push(0);
            r.push(0);
            r.push(0);
            break;
        }
        default:
            log_call(req, "command");
            req.reply(1, 0);
        }
    }
};

} // namespace

void register_frd() { register_service({"frd:u", "frd:a"}, std::make_shared<Frd>()); }

} // namespace hle
