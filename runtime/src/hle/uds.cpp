// nwm::UDS: local wireless service (offline). Answers local-play initialization, scanning,
// hosting, and packet calls cleanly without opening host sockets or relays.
#include "service.h"

#include "kernel/kernel.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace hle {
namespace {

constexpr uint64_t SIGNAL_DELAY_NS = 20'000'000; // status changes signaled shortly after reply
constexpr uint16_t BROADCAST = 0xFFFF;
constexpr uint32_t NETWORK_INFO_SIZE = 0x108, NODE_INFO_SIZE = 0x28, MAX_NODES = 16;
constexpr uint32_t ERR_NOT_FOUND = 0xC86113F2;

enum NetworkStatus : uint32_t { NOT_CONNECTED = 3, CONNECTED_AS_HOST = 6, CONNECTED_AS_CLIENT = 9 };
enum ChangeReason : uint32_t { NO_REASON = 0, CONNECTION_ESTABLISHED = 1 };

using Mac = std::array<uint8_t, 6>;
using NodeInfo = std::array<uint8_t, NODE_INFO_SIZE>;

struct Uds : Service {
    std::shared_ptr<kernel::Event> connection_event =
        std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "UDS connection status");

    struct Binding {
        uint8_t channel = 0;
        uint16_t from = BROADCAST;
        uint32_t capacity = 0;
        std::shared_ptr<kernel::Event> event;
    };
    std::map<uint32_t, Binding> binds;

    struct Node {
        bool here = false;
        Mac mac{};
        NodeInfo info{};
    };

    Mac me{};
    NodeInfo my_info{};
    uint32_t status = NOT_CONNECTED, reason = NO_REASON;
    uint16_t node_id = 0;
    uint16_t changed_nodes = 0;
    std::array<Node, MAX_NODES> nodes{};
    std::vector<uint8_t> network_info;
    uint32_t session = 0;
    std::set<uint32_t> seen_commands;

    Uds() : Service("nwm::UDS") {}

    // savestates: only while local wireless is not in use
    void state(state::Io &io) override {
        kernel::ref(io, connection_event);
        bool idle = binds.empty() && status == NOT_CONNECTED && network_info.empty();
        io.flag(idle);
        if (!idle) io.fail("local wireless is in use");
    }

    bool in_static(const Request &req, int n, uint32_t &addr, uint32_t &size) {
        uint32_t translates = req.header() & 0x3F, at = 1 + req.normal_count(), end = at + translates;
        for (int found = 0; at < end && at + 1 < 64;) {
            uint32_t d = req.in[at];
            if ((d & 0xF) == 0x2) {
                if (found++ == n) {
                    size = d >> 14, addr = req.in[at + 1];
                    return true;
                }
                at += 2;
            } else if ((d & 0xE) == 0) {
                at += (d >> 26) + 2;
            } else {
                at += 2;
            }
        }
        return false;
    }

    bool out_buffer(const Request &req, uint32_t &addr, uint32_t &size) {
        uint32_t translates = req.header() & 0x3F, at = 1 + req.normal_count();
        for (uint32_t i = 0; i + 1 < translates + 1 && at + 1 < 64; i++, at++) {
            uint32_t d = req.in[at];
            if ((d & 0xE) == 0xC || (d & 0xE) == 0xA) {
                size = d >> 4, addr = req.in[at + 1];
                return true;
            }
            if ((d & 0xE) == 0x0) at += (d >> 26) + 1;
            else at++;
        }
        return false;
    }

    void log_call(const Request &req, const char *what) {
        std::string args;
        for (uint32_t i = 0; i < std::min<uint32_t>(req.normal_count(), 8); i++) {
            char buf[12];
            std::snprintf(buf, sizeof buf, " %08x", req.arg(int(i)));
            args += buf;
        }
        LOG_IPC("uds: %s (%#06x)%s", what, req.id(), args.c_str());
    }

    uint16_t node_bitmask() const {
        uint16_t mask = 0;
        for (uint32_t i = 0; i < MAX_NODES; i++)
            if (nodes[i].here) mask |= uint16_t(1u << i);
        return mask;
    }

    uint8_t max_nodes() const { return network_info.size() > 0x1D ? network_info[0x1D] : 0; }

    void signal_after_reply() {
        kernel::schedule_timer(SIGNAL_DELAY_NS, [this, now = session] {
            if (session == now && status != NOT_CONNECTED) connection_event->signal();
        });
    }

    void leave_network(uint32_t why) {
        if (status == NOT_CONNECTED) return;
        nodes = {}, network_info.clear();
        changed_nodes = 0;
        status = NOT_CONNECTED, node_id = 0, reason = why;
        connection_event->signal();
    }

    void handle(Request &req) override {
        if (seen_commands.insert(req.id()).second) LOG_IPC("uds: first call of %#06x", req.id());
        switch (req.id()) {
        case 0x0001:   // Initialize (deprecated)
        case 0x001B: { // InitializeWithVersion
            log_call(req, "Initialize");
            std::memcpy(me.data(), mem::ptr(mem::SHARED_PAGE + 0x60), 6);
            for (uint32_t i = 0; i < NODE_INFO_SIZE / 4; i++) {
                uint32_t w = req.arg(1 + int(i));
                std::memcpy(my_info.data() + i * 4, &w, 4);
            }
            status = NOT_CONNECTED, node_id = 0, reason = NO_REASON;
            connection_event->clear();
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(connection_event)});
            break;
        }
        case 0x0003: // Shutdown
            log_call(req, "Shutdown");
            nodes = {}, network_info.clear();
            status = NOT_CONNECTED, node_id = 0;
            binds.clear();
            req.reply(1, 0);
            break;
        case 0x000B: { // GetConnectionStatus
            uint16_t mask = status == NOT_CONNECTED ? 0 : node_bitmask();
            auto r = req.reply(13, 0);
            r.push(status);
            r.push(reason);
            r.push(node_id | uint32_t(changed_nodes) << 16);
            for (uint32_t i = 0; i < MAX_NODES; i += 2)
                r.push((mask >> i & 1 ? i + 1 : 0) | (mask >> (i + 1) & 1 ? i + 2 : 0) << 16);
            uint32_t total = uint32_t(std::popcount(mask));
            r.push(total | uint32_t(max_nodes()) << 8 | uint32_t(mask) << 16);
            changed_nodes = 0;
            break;
        }
        case 0x000F: { // RecvBeaconBroadcastData -> 0 nearby networks offline
            log_call(req, "Scan");
            uint32_t addr = 0, size = 0;
            if (out_buffer(req, addr, size) && size >= 12) {
                uint32_t reply_header[3] = {size, 12, 0};
                std::memcpy(mem::ptr(addr), reply_header, sizeof reply_header);
            }
            auto r = req.reply(1, 2);
            r.push((size << 4) | 0xC);
            r.push(addr);
            break;
        }
        case 0x001F: { // DecryptBeaconData
            std::vector<uint8_t> out(MAX_NODES * NODE_INFO_SIZE, 0);
            auto r = req.reply(1, 2);
            req.push_static_buffer(r, 0, out.data(), uint32_t(out.size()));
            break;
        }
        case 0x0010: { // SetApplicationData
            log_call(req, "SetApplicationData");
            uint32_t addr = 0, size = 0;
            in_static(req, 0, addr, size);
            size = std::min<uint32_t>({req.arg(0), size, 0xC8});
            if (network_info.size() == NETWORK_INFO_SIZE && addr) {
                network_info[0x3F] = uint8_t(size);
                std::memcpy(network_info.data() + 0x40, mem::ptr(addr), size);
            }
            req.reply(1, 0);
            break;
        }
        case 0x0011: { // GetApplicationData
            uint32_t size = network_info.size() == NETWORK_INFO_SIZE ? std::min<uint32_t>(network_info[0x3F], req.arg(0)) : 0;
            auto r = req.reply(2, 2);
            r.push(size);
            req.push_static_buffer(r, 0, size ? network_info.data() + 0x40 : nullptr, size);
            break;
        }
        case 0x0012: { // Bind
            log_call(req, "Bind");
            Binding &b = binds[req.arg(0)];
            b = {};
            b.capacity = req.arg(1), b.channel = uint8_t(req.arg(2)), b.from = uint16_t(req.arg(3));
            b.event = std::make_shared<kernel::Event>(kernel::ResetType::OneShot, "UDS bind");
            auto r = req.reply(1, 2);
            r.push_handles({kernel::add_handle(b.event)});
            break;
        }
        case 0x0013: { // Unbind
            log_call(req, "Unbind");
            binds.erase(req.arg(0));
            auto r = req.reply(5, 0);
            r.push(req.arg(0));
            r.push(0), r.push(0), r.push(0);
            break;
        }
        case 0x0014: { // PullPacket -> empty offline
            auto r = req.reply(3, 2);
            r.push(0), r.push(0);
            req.push_static_buffer(r, 0, nullptr, 0);
            break;
        }
        case 0x0017: // SendTo -> no-op offline
            req.reply(1, 0);
            break;
        case 0x001A: { // GetChannel
            auto r = req.reply(2, 0);
            r.push(status == NOT_CONNECTED || network_info.size() < 7 ? 0 : network_info[6]);
            break;
        }
        case 0x001D: { // BeginHostingNetwork
            log_call(req, "BeginHostingNetwork");
            uint32_t addr = 0, size = 0;
            network_info.assign(NETWORK_INFO_SIZE, 0);
            if (in_static(req, 0, addr, size) && size >= NETWORK_INFO_SIZE)
                std::memcpy(network_info.data(), mem::ptr(addr), NETWORK_INFO_SIZE);
            std::memcpy(network_info.data(), me.data(), 6);
            if (!network_info[6]) network_info[6] = 1;
            network_info[8] = 1;
            network_info[0x1C] = 1;
            nodes = {};
            nodes[0].here = true, nodes[0].mac = me, nodes[0].info = my_info;
            nodes[0].info[0x20] = 1, nodes[0].info[0x21] = 0;
            changed_nodes = 1;
            status = CONNECTED_AS_HOST, node_id = 1, reason = CONNECTION_ESTABLISHED;
            session++;
            signal_after_reply();
            req.reply(1, 0);
            break;
        }
        case 0x0005: // EjectClient
            log_call(req, "EjectClient");
            req.reply(1, 0);
            break;
        case 0x0007: // UpdateNetworkAttribute
            log_call(req, "UpdateNetworkAttribute");
            if (network_info.size() == NETWORK_INFO_SIZE) {
                uint16_t attributes = uint16_t(network_info[0x16] << 8 | network_info[0x17]), bits = uint16_t(req.arg(0));
                attributes = req.arg(1) & 0xFF ? attributes | bits : attributes & ~bits;
                network_info[0x16] = uint8_t(attributes >> 8), network_info[0x17] = uint8_t(attributes);
            }
            req.reply(1, 0);
            break;
        case 0x0008: // DestroyNetwork
        case 0x000A: // DisconnectNetwork
            log_call(req, req.id() == 0x0008 ? "DestroyNetwork" : "DisconnectNetwork");
            leave_network(NO_REASON);
            req.reply(1, 0);
            break;
        case 0x000D: { // GetNodeInformation
            uint16_t id = uint16_t(req.arg(0));
            NodeInfo info{};
            if (id >= 1 && id <= MAX_NODES && nodes[id - 1].here) info = nodes[id - 1].info;
            auto r = req.reply(11, 0);
            for (uint32_t i = 0; i < NODE_INFO_SIZE; i += 4) {
                uint32_t w;
                std::memcpy(&w, info.data() + i, 4);
                r.push(w);
            }
            break;
        }
        case 0x001E: // ConnectToNetwork -> no peers offline
            log_call(req, "ConnectToNetwork");
            req.reply(1, 0, ERR_NOT_FOUND);
            break;
        default:
            log_call(req, "unknown command");
            req.reply(1, 0);
            break;
        }
    }
};

} // namespace

void register_uds() { register_service({"nwm::UDS"}, std::make_shared<Uds>()); }

} // namespace hle
