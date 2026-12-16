// ldr:ro: the loader of CRO modules (dynamic code modules). Their code was recompiled ahead of
// time; loading one rebases and links it (hle/cro.cpp) and points its recompiled code at it.
//
// Copyright (c) 2026 NassCT. Command layout as in Zakuro (fearkov, MIT), see THIRD_PARTY.md.
#include "service.h"

#include "cro.h"
#include "log.h"

namespace cro {
uint32_t link(uint32_t address);
uint32_t unlink(uint32_t address);
} // namespace cro

namespace hle {
namespace {

struct LdrRo : Service {
    LdrRo() : Service("ldr:ro") {}

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: // Initialize(crs buffer, size, address, <process>)
            req.reply(1, 0, cro::initialize(req.arg(0), req.arg(1), req.arg(2)));
            break;
        case 0x0002: // LoadCRR: a list of module hashes to check, which is not done here
        case 0x0003: // UnloadCRR
            req.reply(1, 0);
            break;
        case 0x0004: // LoadCRO(buffer, address, size, data, 0, data size, bss, bss size, auto link,
        case 0x0009: //         fix level, crr, <process>), and its newer version
        {
            uint32_t fixed = 0;
            uint32_t result = cro::load(req.arg(0), req.arg(1), req.arg(2), req.arg(3), req.arg(5), req.arg(6),
                                        req.arg(7), (req.arg(8) & 0xFF) != 0, req.arg(9), &fixed);
            auto r = req.reply(2, 0, result);
            r.push(fixed);
            break;
        }
        case 0x0005: // UnloadCRO(address, 0, buffer, <process>)
            req.reply(1, 0, cro::unload(req.arg(0)));
            break;
        case 0x0006: // LinkCRO(address, ...)
            req.reply(1, 0, cro::link(req.arg(0)));
            break;
        case 0x0007: // UnlinkCRO(address, ...)
            req.reply(1, 0, cro::unlink(req.arg(0)));
            break;
        case 0x0008: // Shutdown
            req.reply(1, 0);
            break;
        default: unimplemented(*this, req);
        }
    }
};

} // namespace

void register_ldr_ro() { register_service({"ldr:ro"}, std::make_shared<LdrRo>()); }

} // namespace hle
