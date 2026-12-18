// ptm:u: power state and pedometer. Reports a charging, lid-open console with a full battery
// and no steps walked.
#include "service.h"

#include "memory.h"

#include <cstring>

namespace hle {
namespace {

struct Ptm : Service {
    Ptm() : Service("ptm") {}

    void reply_u32(Request &req, uint32_t v) {
        auto r = req.reply(2, 0);
        r.push(v);
    }

    void handle(Request &req) override {
        switch (req.id()) {
        case 0x0001: // RegisterAlarmClient
        case 0x0002: // SetRtcAlarm
        case 0x0004: // CancelRtcAlarm
        case 0x000D: // SetPedometerRecordingMode
            req.reply(1, 0);
            break;
        case 0x0003: { // GetRtcAlarm
            auto r = req.reply(3, 0);
            r.push64(0);
            break;
        }
        case 0x0005: reply_u32(req, 1); break; // GetAdapterState: charger connected
        case 0x0006: reply_u32(req, 1); break; // GetShellState: lid open
        case 0x0007: reply_u32(req, 5); break; // GetBatteryLevel: full
        case 0x0008: reply_u32(req, 1); break; // GetBatteryChargeState: charging
        case 0x0009: reply_u32(req, 0); break; // GetPedometerState: not counting
        case 0x000C: reply_u32(req, 0); break; // GetTotalStepCount
        case 0x000E: reply_u32(req, 0); break; // GetPedometerRecordingMode
        case 0x000A: // GetStepHistory(hours, start time) -> u16 steps per hour
        case 0x000B: { // GetStepHistoryAll(days, start time) -> u16 steps per day, into mapped buffer
            uint32_t count = req.arg(0), desc = req.arg(3), dest = req.arg(4);
            uint64_t bytes = uint64_t(count) * 2ull;
            if (bytes && !mem::range_committed(dest, bytes)) {
                req.reply(1, 0, kernel::RESULT_INVALID_COMBINATION);
                break;
            }
            if (bytes) std::memset(mem::ptr(dest), 0, size_t(bytes));
            auto r = req.reply(1, 2);
            r.push(desc);
            r.push(dest);
            break;
        }
        case 0x0807: { // ptm:play GetPlayHistory -> 0 entries (echo any mapped buffer descriptors)
            uint32_t normals = req.normal_count(), translates = req.header() & 0x3Fu;
            auto r = req.reply(2, translates);
            r.push(0);
            for (uint32_t i = 0; i < translates; i++) r.push(req.arg(int(normals + i)));
            break;
        }
        case 0x0808: { // ptm:play GetPlayHistoryStart -> u64 0
            auto r = req.reply(3, 0);
            r.push64(0);
            break;
        }
        case 0x0809: // ptm:play GetPlayHistoryLength -> 0
            reply_u32(req, 0);
            break;
        default:
            unimplemented(*this, req);
        }
    }
};

} // namespace

void register_ptm() { register_service({"ptm:u", "ptm:play", "ptm:gets", "ptm:sysm", "ptm:s"}, std::make_shared<Ptm>()); }

} // namespace hle
