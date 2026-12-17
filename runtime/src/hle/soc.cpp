// soc:U / soc:P: BSD socket service stub (offline). InitializeSockets / ShutdownSockets /
// CloseSockets / AddGlobalSocket succeed; all network operations report unavailable cleanly.
#include "service.h"

#include "log.h"

#include <cstdint>
#include <memory>
#include <set>

namespace hle {
namespace {

constexpr uint32_t ERR_UNAVAILABLE = 0xC8A12402;

struct Soc : Service {
    std::set<uint16_t> logged;

    Soc() : Service("soc:U") {}

    void handle(Request &req) override {
        if (logged.insert(req.id()).second) LOG_IPC("soc: first call of %#06x", req.id());
        switch (req.id()) {
        case 0x0001: // InitializeSockets
        case 0x0019: // ShutdownSockets
        case 0x0021: // CloseSockets
        case 0x0023: // AddGlobalSocket
            req.reply(1, 0);
            break;
        default:
            req.reply(1, 0, ERR_UNAVAILABLE);
            break;
        }
    }
};

} // namespace

void register_soc() { register_service({"soc:U", "soc:P"}, std::make_shared<Soc>()); }

} // namespace hle
