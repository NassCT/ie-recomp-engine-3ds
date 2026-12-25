// APT: applet manager. Handles the application's startup handshake (lock, events, wakeup
// parameter) and system queries. APT:A, APT:U and APT:S share one instance.
#include "service.h"

#include "dump.h"
#include "log.h"
#include "memory.h"
#include "platform.h"
#include "shared_font.h"

#ifndef CLOCKWORK_NO_SDL
#include <SDL3/SDL.h>
#endif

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
constexpr uint32_t SIGNAL_REQUEST = 2;
constexpr uint32_t SIGNAL_RESPONSE = 3;
constexpr uint32_t SIGNAL_WAKEUP_BY_EXIT = 10;
constexpr uint32_t SIGNAL_WAKEUP_BY_CANCEL = 12;

constexpr uint32_t APPID_ERROR = 0x406; // shows an error message or the network agreement
constexpr uint32_t ERROR_RETURN_CODE = 0xEE8; // in its parameter
constexpr uint32_t ERROR_RETURN_SUCCESS = 1;

// PrepareToDoApplicationJump flags: which title the jump starts. 0: the title id and media type
// given; 1: the ones the system stored (the HOME Menu's, none here); 2: the running application
// itself, a restart.
constexpr uint32_t JUMP_USE_INPUT = 0;
constexpr uint32_t MEDIA_GAME_CARD = 2;

struct Parameter {
    uint32_t sender = 0;
    uint32_t signal = 0;
    uint32_t with_screens = 0; // 1: carries the handle of `screens`
    uint32_t size = 0;         // of its data, in `applet_data`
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
    uint32_t applet = 0; // the library applet being started: registered until it is over
    std::vector<uint8_t> applet_data; // what the last one gives back
    std::shared_ptr<kernel::SharedMemory> screens; // the block it gives the game to keep the screens in
    // the application jump being prepared (PrepareToDoApplicationJump)
    bool jump_prepared = false;
    uint64_t jump_title = 0;
    uint32_t jump_media = 0;

    std::shared_ptr<kernel::SharedMemory> shared_font;

    Apt() : Service("APT") {}

    void state(state::Io &io) override {
        kernel::ref(io, lock);
        kernel::ref(io, notification);
        kernel::ref(io, parameter_event);
        io.flag(has_parameter);
        io.value(parameter);
        io.value(cpu_time_limit);
        kernel::ref(io, shared_font);
        io.flag(jump_prepared);
        io.value(jump_title);
        io.value(jump_media);
        io.value(applet);
        kernel::ref(io, screens);
        io.vector(applet_data);
    }

    // The console's shared font block (GetSharedFont): sysdata/shared_font.bin in the data folder
    // or beside the executable, or a clean-room in-memory fallback synthesized from the embedded
    // SIL OFL 1.1 font when no dump is present on disk. Its pointers are absolute, so they are
    // moved to where the block goes (as ctrnative and Zakuro do it, both MIT).
    bool load_shared_font() {
        constexpr uint32_t ADDRESS = SHARED_FONT_ADDRESS;
        std::filesystem::path font_path = platform::data_dir() / "sysdata" / "shared_font.bin";
        std::error_code ec;
#ifndef CLOCKWORK_NO_SDL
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
#endif
        std::vector<uint8_t> font;
        bool using_fallback = false;
        if (std::filesystem::is_regular_file(font_path, ec)) {
            const uint64_t disk_size = std::filesystem::file_size(font_path, ec);
            if (!ec && disk_size > 0 && disk_size <= SHARED_FONT_MAX_SIZE) {
                std::ifstream in(font_path, std::ios::binary);
                font.assign(std::istreambuf_iterator<char>(in), {});
            }
        }
        bool ready = is_valid_shared_font(font) && relocate_shared_font(font, ADDRESS);
        if (!ready) {
            font = synthesize_shared_font();
            using_fallback = true;
            if (!is_valid_shared_font(font) || !relocate_shared_font(font, ADDRESS)) {
                LOG("APT: could not prepare fallback shared font");
                return false;
            }
        }
        const uint64_t size64 = mem::page_up(font.size());
        if (size64 == 0 || size64 > SHARED_FONT_MAX_SIZE || size64 > mem::VRAM_BASE - ADDRESS) {
            LOG("APT: shared font size out of bounds (%zu bytes)", font.size());
            return false;
        }
        const uint32_t size = uint32_t(size64);
        mem::commit(ADDRESS, size);
        kernel::k().regions[ADDRESS] = {size, 1, 6}; // R, Shared
        std::memcpy(mem::ptr(ADDRESS), font.data(), font.size());
        shared_font = std::make_shared<kernel::SharedMemory>();
        shared_font->address = ADDRESS;
        shared_font->size = size;
        shared_font->mapped = true;
        shared_font->name = "shared font";
        if (using_fallback)
            LOG("APT: using built-in fallback shared font, %zu KiB at %08x", font.size() / 1024, ADDRESS);
        else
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
            send_parameter({APPID_HOMEMENU, SIGNAL_WAKEUP, 0, 0});
            break;
        case 0x0004: // Finalize(app id)
            req.reply(1, 0);
            break;
        case 0x0005: { // GetAppletManInfo(in_pos) -> out_pos, requested_app, home_menu, active_app
            auto r = req.reply(5, 0);
            r.push(0);
            r.push(0);
            r.push(APPID_HOMEMENU);
            r.push(APPID_APPLICATION);
            break;
        }
        case 0x0009: { // IsRegistered(app id): the application, the HOME Menu, and the library applet the game starts,
                       // which it waits for without a limit
            uint32_t app = req.arg(0);
            bool registered = app == APPID_HOMEMENU || app == APPID_APPLICATION || app == 0 || app == applet;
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
        case 0x000C: { // SendParameter(sender, destination, signal, size, handle, buffer)
            const uint32_t to = req.arg(1), signal = req.arg(2), size = req.arg(3);
            const uint32_t buffer = req.arg(7);
            req.reply(1, 0);
            // The library applet being started is asked for a block to keep the screens in, and the game waits for it.
            // The buffer describes the screens; its first word is the block's size.
            if (to == applet && applet && signal == SIGNAL_REQUEST) {
                screens = std::make_shared<kernel::SharedMemory>();
                screens->name = "applet screens";
                const bool readable = size >= 4 && buffer && mem::is_committed(buffer) && mem::is_committed(buffer + 3);
                screens->size = std::clamp<uint32_t>(readable ? mem::read32(buffer) : 0, mem::PAGE, 0x400000);
                send_parameter({applet, SIGNAL_RESPONSE, 1, 0});
            }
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
            r.push(parameter.size);
            // a handle each time: the game may close the one it had from a glance
            r.push_handles({parameter.with_screens && screens ? kernel::add_handle(screens) : 0}, true);
            req.push_static_buffer_clamped(r, 0, applet_data.data(), std::min(parameter.size, req.arg(1)));
            if (req.id() == 0x000D) has_parameter = false;
            LOG_IPC("APT %sParameter -> signal %u from %#x", req.id() == 0x000D ? "Receive" : "Glance",
                    parameter.signal, parameter.sender);
            break;
        }
        case 0x000F: { // CancelParameter(check_sender, sender_app_id, check_receiver, receiver_app_id) -> cancelled
            bool cancelled = false;
            if (has_parameter) {
                bool check_sender = (req.arg(0) & 0xFFu) != 0;
                if (!check_sender || parameter.sender == req.arg(1)) {
                    has_parameter = false;
                    cancelled = true;
                }
            }
            auto r = req.reply(2, 0);
            r.push(cancelled ? 1u : 0u);
            break;
        }
        case 0x0015: // PrepareToStartApplication
        case 0x0016: // PreloadLibraryApplet(app id)
        case 0x0017: // FinishPreloadingLibraryApplet(app id)
        case 0x0018: // PrepareToStartLibraryApplet(app id)
            LOG_IPC("APT library/app prep %#06x (app %#x)", req.id(), req.arg(0));
            if (req.id() == 0x0018) applet = req.arg(0);
            req.reply(1, 0);
            break;
        case 0x001E: { // StartLibraryApplet(app id, parameter size, handle, parameter): over at once. The error
                       // page ends as read, its parameter given back: told that it was cancelled, the game leaves for the
                       // HOME Menu. The others (keyboard, Mii...) have nothing true to give back: cancelled.
            const uint32_t app_id = req.arg(0), from = req.arg(5);
            const bool error_page = app_id == APPID_ERROR;
            const uint32_t size = error_page ? std::min<uint32_t>(req.arg(1), 0x1000) : 0;
            applet_data.assign(size, 0);
            for (uint32_t i = 0; i < size && from; i++)
                if (mem::is_committed(from + i)) applet_data[i] = *mem::ptr(from + i);
            if (size >= ERROR_RETURN_CODE + 4)
                std::memcpy(&applet_data[ERROR_RETURN_CODE], &ERROR_RETURN_SUCCESS, 4);
            uint32_t words[2] = {};
            std::memcpy(words, applet_data.data(), std::min<size_t>(size, sizeof words));
            LOG("apt: library applet %#x (%u bytes: %08x %08x): not here, over at once", app_id, size, words[0], words[1]);
            req.reply(1, 0);
            applet = 0;
            send_parameter({app_id, error_page ? SIGNAL_WAKEUP_BY_EXIT : SIGNAL_WAKEUP_BY_CANCEL, 0, size});
            break;
        }
        case 0x0031: { // PrepareToDoApplicationJump(flags, title id low, high, media type)
            const uint32_t flags = req.arg(0) & 0xFF;
            const uint64_t self = dump().program_id();
            if (flags == JUMP_USE_INPUT) {
                jump_title = uint64_t(req.arg(1)) | (uint64_t(req.arg(2)) << 32);
                jump_media = req.arg(3) & 0xFF;
            } else { // the current application (no HOME Menu here to have stored another one)
                jump_title = self;
                jump_media = MEDIA_GAME_CARD;
            }
            jump_prepared = true;
            LOG("apt: application jump prepared (flags %u) to %016llx%s", flags, (unsigned long long)jump_title,
                jump_title == self ? ", the game itself" : "");
            req.reply(1, 0);
            break;
        }
        case 0x0032: { // DoApplicationJump(parameter size, HMAC size, parameter, HMAC)
            const uint64_t self = dump().program_id();
            if (!jump_prepared) {
                LOG("apt: application jump without PrepareToDoApplicationJump: ignored");
            } else if (jump_title == self) {
                // the console ends this process and starts it again: svcExitProcess restarts it here
                kernel::restart_on_exit.store(true, std::memory_order_release);
                LOG("apt: the game asks to start again (parameter %u bytes): it restarts when its process ends",
                    req.arg(0));
            } else {
                LOG("apt: jump to another title (%016llx) cannot be done here: the game ends when it exits",
                    (unsigned long long)jump_title);
            }
            jump_prepared = false;
            req.reply(1, 0);
            break;
        }
        case 0x0033: { // GetProgramIdOnApplicationJump -> current title, media, target title, media
            const uint64_t self = dump().program_id();
            const uint64_t target = jump_title ? jump_title : self;
            auto r = req.reply(7, 0);
            r.push(uint32_t(self));
            r.push(uint32_t(self >> 32));
            r.push(MEDIA_GAME_CARD);
            r.push(uint32_t(target));
            r.push(uint32_t(target >> 32));
            r.push(jump_title ? jump_media : MEDIA_GAME_CARD);
            break;
        }
        case 0x003B: // CancelLibraryApplet(exiting): none running
            applet = 0;
            [[fallthrough]];
        case 0x003C: // SendDspSleep
        case 0x003D: // SendDspWakeUp
        case 0x003F: // ReplySleepNotificationComplete
        case 0x0040: // SendCaptureBufferInfo
        case 0x0042: // SleepSystem
        case 0x0043: // NotifyToWait(app id)
        case 0x0049: // Reboot
            req.reply(1, 0);
            break;
        case 0x0045: { // GetWirelessRebootInfo(size) -> static buffer of zeros
            uint32_t size = std::min<uint32_t>(req.arg(0), 0x100u);
            uint8_t zeros[0x100] = {};
            auto r = req.reply(1, 2);
            req.push_static_buffer(r, 0, zeros, size);
            break;
        }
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
        case 0x0052: // Query/SetWirelessRebootInfo / sleep check -> safe ok
            req.reply(1, 0);
            req.cmd[2] = 0;
            break;
        case 0x0055: // SetScreenCapPostPermission(permission)
            req.reply(1, 0);
            break;
        case 0x0056: { // GetScreenCapPostPermission -> 0 (not set)
            auto r = req.reply(2, 0);
            r.push(0);
            break;
        }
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
        case 0x003E: // ReplySleepQuery / e-manual query: carry on cleanly
            LOG("apt: command %#06x (args %08x %08x): handled locally", req.id(), req.arg(0), req.arg(1));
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
