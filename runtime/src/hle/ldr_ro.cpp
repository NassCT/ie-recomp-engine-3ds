// ldr:ro: the loader of CRO modules (dynamic code modules). Their code was recompiled ahead of
// time; loading one rebases and links it (hle/cro.cpp) and points its recompiled code at it.
//
// Copyright (c) 2026 NassCT. Command layout as in Zakuro (fearkov, MIT), see THIRD_PARTY.md.
#include "service.h"

#include "cro.h"
#include "log.h"

namespace hle {
namespace {

struct LdrRo : Service {
    LdrRo() : Service("ldr:ro") {}

    // Release k().lock while keeping the calling guest thread as k().current: no other guest
    // thread can run or touch CRO memory, while kernel timers (DSP audio, VBlank) keep running
    // during heavy CRO rebasing and linking (e.g. ina_main3ogre).
    template <typename Fn> static auto run_unlocked(Request &req, Fn &&fn) {
        if (req.lock && req.lock->owns_lock()) {
            req.lock->unlock();
            struct Relock {
                std::unique_lock<std::mutex> *lk;
                ~Relock() { lk->lock(); }
            } guard{req.lock};
            return fn();
        }
        return fn();
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: { // Initialize(crs buffer, size, address, <process>)
            uint32_t result = run_unlocked(req, [&] { return cro::initialize(req.arg(0), req.arg(1), req.arg(2)); });
            req.reply(1, 0, result);
            break;
        }
        case 0x0002: // LoadCRR: a list of module hashes to check, which is not done here
        case 0x0003: // UnloadCRR
            req.reply(1, 0);
            break;
        case 0x0004: // LoadCRO(buffer, address, size, data, 0, data size, bss, bss size, auto link,
        case 0x0009: //         fix level, crr, <process>), and its newer version
        {
            uint32_t fixed = 0;
            uint32_t result = run_unlocked(req, [&] {
                return cro::load(req.arg(0), req.arg(1), req.arg(2), req.arg(3), req.arg(5), req.arg(6), req.arg(7),
                                 (req.arg(8) & 0xFF) != 0, req.arg(9), &fixed);
            });
            auto r = req.reply(2, 0, result);
            r.push(fixed);
            break;
        }
        case 0x0005: { // UnloadCRO(address, 0, buffer, <process>)
            uint32_t result = run_unlocked(req, [&] { return cro::unload(req.arg(0)); });
            req.reply(1, 0, result);
            break;
        }
        case 0x0006: { // LinkCRO(address, ...)
            uint32_t result = run_unlocked(req, [&] { return cro::link(req.arg(0)); });
            req.reply(1, 0, result);
            break;
        }
        case 0x0007: { // UnlinkCRO(address, ...)
            uint32_t result = run_unlocked(req, [&] { return cro::unlink(req.arg(0)); });
            req.reply(1, 0, result);
            break;
        }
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
