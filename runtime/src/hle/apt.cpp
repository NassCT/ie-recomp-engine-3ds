// APT: applet manager. Handles the application's startup handshake (lock, events, wakeup
// parameter) and system queries. APT:A, APT:U and APT:S share one instance.
#include "service.h"

#include "log.h"
#include "memory.h"
#include "platform.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace hle {
namespace {

constexpr uint32_t APPID_HOMEMENU = 0x101;
constexpr uint32_t APPID_APPLICATION = 0x300;
constexpr uint32_t SIGNAL_WAKEUP = 1;

struct Parameter {
    uint32_t sender = 0;
    uint32_t signal = 0;
    kernel::Handle handle = 0;
};

struct Apt : Service {
    std::shared_ptr<kernel::Mutex> lock = std::make_shared<kernel::Mutex>();
    std::shared_ptr<kernel::Event> notification =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "APT notification");
    std::shared_ptr<kernel::Event> parameter_event =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "APT parameter");
    bool has_parameter = false;
    Parameter parameter;
    uint32_t cpu_time_limit = 0;

    std::shared_ptr<kernel::SharedMemory> shared_font;

    Apt() : Service("APT") {}

    // The console's shared font block (GetSharedFont): sysdata/shared_font.bin in the data folder
    // or beside the executable, a dump of the console's own or a stand-in. Its pointers are
    // absolute, so they are moved to where the block goes (as ctrnative and Zakuro do it, both MIT)
    bool load_shared_font() {
        constexpr uint32_t ADDRESS = 0x18000000; // where the console's linear mapping shows it
        std::filesystem::path font_path = platform::data_dir() / "sysdata" / "shared_font.bin";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(font_path, ec)) {
            if (const char *base = SDL_GetBasePath()) {
                std::filesystem::path base_dir(base);
                if (base_dir.filename().empty()) base_dir = base_dir.parent_path();
                for (const auto &candidate : {base_dir / "sysdata" / "shared_font.bin",
                                              base_dir.parent_path() / "sysdata" / "shared_font.bin"}) {
                    if (std::filesystem::is_regular_file(candidate, ec)) {
                        font_path = candidate;
                        break;
                    }
                }
            }
        }
        std::ifstream in(font_path, std::ios::binary);
        std::vector<uint8_t> font{std::istreambuf_iterator<char>(in), {}};
        if (font.size() <= 0x84 || (std::memcmp(&font[0x80], "CFNU", 4) && std::memcmp(&font[0x80], "CFNT", 4))) {
            LOG("APT: no shared font (sysdata/shared_font.bin in the data folder)");
            return false;
        }
        auto get = [&](uint32_t at) { uint32_t v = 0; if (at + 4 <= font.size()) std::memcpy(&v, &font[at], 4); return v; };
        auto put = [&](uint32_t at, uint32_t v) { if (at + 4 <= font.size()) std::memcpy(&font[at], &v, 4); };
        put(0, 2); // loaded
        uint16_t header_size = 0;
        std::memcpy(&header_size, &font[0x86], 2);
        uint32_t finf = 0, tglp = 0;
        for (uint32_t at = 0x80 + header_size, n = 0; n < std::min(get(0x90), 16u) && at + 8 <= font.size(); ++n) {
            if (!std::memcmp(&font[at], "FINF", 4) && !finf) finf = at;
            if (!std::memcmp(&font[at], "TGLP", 4) && !tglp) tglp = at;
            if (!get(at + 4) || (finf && tglp)) break;
            at += get(at + 4);
        }
        if (finf && tglp) {
            const uint32_t delta = ADDRESS - (get(finf + 16) - (tglp + 8));
            auto moved = [&](uint32_t at) { put(at, get(at) + delta); return get(at); };
            for (uint32_t f : {16u, 20u, 24u}) moved(finf + f);
            moved(tglp + 28);
            for (auto [first, link] : {std::pair{finf + 20, 4u}, std::pair{finf + 24, 8u}}) {
                uint32_t body = get(first);
                for (int i = 0; i < 256 && body >= ADDRESS; ++i) {
                    uint64_t off = uint64_t(body - ADDRESS) + link;
                    if (off + 4 > font.size() || !get(uint32_t(off))) break;
                    body = moved(uint32_t(off));
                }
            }
        }
        const uint32_t size = uint32_t(mem::page_up(font.size()));
        mem::commit(ADDRESS, size);
        kernel::k().regions[ADDRESS] = {size, 1, 6}; // R, Shared
        std::memcpy(mem::ptr(ADDRESS), font.data(), font.size());
        shared_font = std::make_shared<kernel::SharedMemory>();
        shared_font->address = ADDRESS;
        shared_font->size = size;
        shared_font->mapped = true;
        shared_font->name = "shared font";
        LOG("APT: shared font, %zu KiB at %08x", font.size() / 1024, ADDRESS);
        return true;
    }

    void send_parameter(Parameter p) {
        parameter = p;
        has_parameter = true;
        parameter_event->signal();
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: { // GetLockHandle(attributes) -> attributes, power state, lock
            auto r = req.reply(3, 2);
            r.push(req.arg(0));
            r.push(0);
            r.push_handles({kernel::add_handle(lock)});
            break;
        }
        case 0x0002: { // Initialize(app id, attributes) -> notification event, parameter event
            auto r = req.reply(1, 3);
            r.push_handles({kernel::add_handle(notification), kernel::add_handle(parameter_event)});
            LOG_IPC("APT Initialize app id %#x", req.arg(0));
            break;
        }
        case 0x0003: // Enable(attributes): the system answers by waking the application
            req.reply(1, 0);
            send_parameter({APPID_HOMEMENU, SIGNAL_WAKEUP, 0});
            break;
        case 0x0009: { // IsRegistered(app id): only the application and the HOME Menu exist here
            uint32_t app = req.arg(0);
            bool registered = app == APPID_HOMEMENU || app == APPID_APPLICATION || app == 0;
            LOG_IPC("APT IsRegistered(%#x) -> %d", app, registered);
            auto r = req.reply(2, 0);
            r.push(registered);
            break;
        }
        case 0x000B: { // InquireNotification(app id) -> signal (0: none)
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x000D:   // ReceiveParameter(app id, buffer size)
        case 0x000E: { // GlanceParameter: same, but leaves the parameter in place
            if (!has_parameter) {
                req.reply(1, 0, 0xC8A0CFEF); // no parameter waiting
                break;
            }
            auto r = req.reply(4, 4);
            r.push(parameter.sender);
            r.push(parameter.signal);
            r.push(0); // parameter data size
            r.push_handles({parameter.handle}, true);
            req.push_static_buffer(r, 0, nullptr, 0);
            if (req.id() == 0x000D) has_parameter = false;
            LOG_IPC("APT %sParameter -> signal %u from %#x", req.id() == 0x000D ? "Receive" : "Glance",
                    parameter.signal, parameter.sender);
            break;
        }
        case 0x003B: // CancelLibraryApplet(exiting): none running
        case 0x0043: // NotifyToWait(app id)
            req.reply(1, 0);
            break;
        case 0x004B: { // AppletUtility(utility, input size, output size, input) -> result, output
            uint32_t out_size = std::min<uint32_t>(req.arg(2), 0x100);
            uint8_t zeros[0x100] = {};
            auto r = req.reply(2, 2);
            r.push(kernel::RESULT_OK);
            req.push_static_buffer(r, 0, zeros, out_size);
            LOG_IPC("APT AppletUtility %u (in %u, out %u)", req.arg(0), req.arg(1), req.arg(2));
            break;
        }
        case 0x004F: // SetAppCpuTimeLimit(fixed, percent)
            cpu_time_limit = req.arg(1);
            req.reply(1, 0);
            break;
        case 0x0050: { // GetAppCpuTimeLimit
            auto r = req.reply(2, 0);
            r.push(cpu_time_limit);
            break;
        }
        case 0x0044: { // GetSharedFont -> address, block
            if (!shared_font && !load_shared_font()) {
                req.reply(1, 0, 0xFFFFFFFF);
                break;
            }
            auto r = req.reply(2, 2);
            r.push(shared_font->address);
            r.push_handles({kernel::add_handle(shared_font)});
            break;
        }
        case 0x0051: { // GetStartupArgument(size, type) -> exists, argument: started from the HOME Menu, none
            uint32_t size = std::min<uint32_t>(req.arg(0), 0x1000);
            static const uint8_t zeros[0x1000] = {};
            auto r = req.reply(2, 2);
            r.push(0);
            req.push_static_buffer(r, 0, zeros, size);
            LOG_IPC("APT GetStartupArgument (type %u, %u bytes)", req.arg(1), size);
            break;
        }
        case 0x0055: // SetScreenCapPostPermission(permission)
            req.reply(1, 0);
            break;
        case 0x0101: { // GetTargetPlatform -> 0: old 3DS
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x0102: { // CheckNew3DS -> 0
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        case 0x003E: // asked when a game opens its e-manual, which isn't available here: carry on
            LOG("apt: command %#06x (args %08x %08x): no e-manual here", req.id(), req.arg(0), req.arg(1));
            req.reply(1, 0);
            break;
        case 0x0103: { // GetApplicationRunningMode -> 0: a regular 3DS (multiplayer menus ask)
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

void register_apt() { register_service({"APT:A", "APT:U", "APT:S"}, std::make_shared<Apt>()); }

} // namespace hle
