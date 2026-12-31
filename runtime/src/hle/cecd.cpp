// cecd:u: StreetPass. Reports an idle StreetPass daemon with nothing exchanged.
#include "service.h"

#include "hle/fs.h"
#include "log.h"
#include "memory.h"
#include "platform.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace hle {
namespace {

constexpr uint32_t ERR_NOT_FOUND = 0xC880BBFA;

// StreetPass mailbox files: one host file per (title, CEC path type)
std::filesystem::path box_file(uint32_t title, uint32_t type) {
    char name[32];
    std::snprintf(name, sizeof name, "%08x_%u.bin", title, type);
    auto dir = platform::state_dir() / "cec";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / name;
}

struct Cecd : Service {
    std::shared_ptr<kernel::Event> info = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "CECD info");
    std::shared_ptr<kernel::Event> change =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "CECD state change");
    std::filesystem::path current_raw_path;

    Cecd() : Service("cecd") {}

    void state(state::Io &io) override {
        kernel::ref(io, info);
        kernel::ref(io, change);
        std::u8string u = current_raw_path.u8string();
        std::string text(u.begin(), u.end());
        io.string(text);
        if (!io.loading()) return;
        current_raw_path = std::filesystem::path(std::u8string(text.begin(), text.end()));
        if (io.disk_untouched && !current_raw_path.empty() && !fs::in_data_folder(current_raw_path))
            io.fail("a StreetPass file outside the data folder");
    }

    static void reply_echo_translates(Request &req, uint32_t result = kernel::RESULT_OK) {
        uint32_t normals = req.normal_count(), translates = req.header() & 0x3Fu;
        auto r = req.reply(1, translates, result);
        for (uint32_t i = 0; i < translates; i++) r.push(req.arg(int(normals + i)));
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: { // OpenRawFile(title, path_type, open_flag) -> file_size
            auto p = box_file(req.arg(0), req.arg(1));
            const uint32_t flags = req.arg(2);
            std::error_code ec;
            if (std::filesystem::exists(p, ec) && !ec) {
                auto sz = std::filesystem::file_size(p, ec);
                current_raw_path = p;
                auto r = req.reply(2, 0);
                r.push(ec ? 0u : uint32_t(sz));
            } else if ((flags & 0x0Cu) != 0) { // write or create flag
                current_raw_path = p;
                auto r = req.reply(2, 0);
                r.push(0u);
            } else {
                current_raw_path.clear();
                req.reply(1, 0, ERR_NOT_FOUND);
            }
            break;
        }
        case 0x0002: { // ReadRawFile(size, mapped buffer) -> bytes read
            uint32_t size = req.arg(0), desc = req.arg(1), dest = req.arg(2);
            if (size && !mem::range_committed(dest, size)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            uint32_t n = 0;
            if (!current_raw_path.empty() && size) {
                std::ifstream f(current_raw_path, std::ios::binary);
                if (f) {
                    std::vector<char> data((std::istreambuf_iterator<char>(f)), {});
                    n = std::min<uint32_t>(size, uint32_t(data.size()));
                    if (n) std::memcpy(mem::ptr(dest), data.data(), n);
                }
            }
            auto r = req.reply(2, 2);
            r.push(n);
            r.push(desc);
            r.push(dest);
            break;
        }
        case 0x0003: // ReadMessage -> offline, no StreetPass messages
        case 0x0004: // ReadMessageWithHMAC
            req.reply(1, 0, ERR_NOT_FOUND);
            break;
        case 0x0005: { // WriteRawFile(size, mapped buffer)
            uint32_t size = req.arg(0), desc = req.arg(1), src = req.arg(2);
            if (size && !mem::range_committed(src, size)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            if (!current_raw_path.empty() && size) {
                std::ofstream(current_raw_path, std::ios::binary)
                    .write(reinterpret_cast<const char *>(mem::ptr(src)), size);
            }
            auto r = req.reply(1, 2);
            r.push(desc);
            r.push(src);
            break;
        }
        case 0x0006: // WriteMessage
        case 0x0007: // WriteMessageWithHMAC
            reply_echo_translates(req);
            break;
        case 0x0008: // Delete(title, path_type, ...)
        case 0x0009: { // SetData / Delete(title, path_type, ...)
            std::error_code ec;
            std::filesystem::remove(box_file(req.arg(0), req.arg(1)), ec);
            reply_echo_translates(req);
            break;
        }
        case 0x000A: { // GetSystemInfo / ReadData(dest_size, info_type, param_size, param_buf, dest_buf)
            uint32_t dest_size = req.arg(0);
            uint32_t normals = req.normal_count(), translates = req.header() & 0x3Fu;
            uint32_t dest_addr = 0;
            if (translates >= 4) dest_addr = req.arg(int(normals + 3));
            else if (translates >= 2) dest_addr = req.arg(int(normals + 1));
            if (dest_size && dest_addr) {
                if (!mem::range_committed(dest_addr, dest_size)) {
                    req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                    break;
                }
                std::memset(mem::ptr(dest_addr), 0, dest_size);
            }
            reply_echo_translates(req);
            break;
        }
        case 0x000B: // Start(command)
        case 0x000C: // Stop(command)
        case 0x000D: // GetCecInfoBuffer
            req.reply(1, 0);
            break;
        case 0x000E: { // GetCecStateAbbreviated: 1 = idle
            auto r = req.reply(2, 0);
            r.push(1);
            break;
        }
        case 0x000F: { // GetCecInfoEventHandle
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(info)});
            break;
        }
        case 0x0010: { // GetChangeStateEventHandle
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(change)});
            break;
        }
        case 0x0011: { // OpenAndWrite(size, title, path type, flags, pid, buffer)
            uint32_t size = req.arg(0), desc = req.arg(6), src = req.arg(7);
            if (size && !mem::range_committed(src, size)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            std::ofstream out(box_file(req.arg(1), req.arg(2)), std::ios::binary);
            if (size) out.write(reinterpret_cast<const char *>(mem::ptr(src)), size);
            auto r = req.reply(1, 2);
            r.push(desc);
            r.push(src);
            break;
        }
        case 0x0012: { // OpenAndRead(size, title, path type, flags, pid, buffer) -> bytes read
            uint32_t size = req.arg(0), desc = req.arg(6), dest = req.arg(7);
            if (size && !mem::range_committed(dest, size)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            std::ifstream f(box_file(req.arg(1), req.arg(2)), std::ios::binary);
            if (!f) {
                req.reply(1, 0, ERR_NOT_FOUND);
                break;
            }
            std::vector<char> data((std::istreambuf_iterator<char>(f)), {});
            uint32_t n = std::min<uint32_t>(size, uint32_t(data.size()));
            if (n) std::memcpy(mem::ptr(dest), data.data(), n);
            auto r = req.reply(2, 2);
            r.push(n);
            r.push(desc);
            r.push(dest);
            break;
        }
        case 0x0013: { // GetEventLog / CecInfo query -> 0 entries, echo any translates
            uint32_t normals = req.normal_count(), translates = req.header() & 0x3Fu;
            auto r = req.reply(2, translates);
            r.push(0);
            for (uint32_t i = 0; i < translates; i++) r.push(req.arg(int(normals + i)));
            break;
        }
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

void register_cecd() { register_service({"cecd:u", "cecd:s"}, std::make_shared<Cecd>()); }

} // namespace hle
