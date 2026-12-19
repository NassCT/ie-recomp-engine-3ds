#include "service.h"

#include "log.h"
#include "memory.h"

#include <cstring>
#include <functional>
#include <algorithm>
#include <map>
#include <vector>

namespace hle {

std::shared_ptr<Service> make_srv();
std::shared_ptr<Service> make_errf();
void register_apt();
void register_stubs();
void register_fs();
void register_cfg();
void register_hid();
void register_ptm();
void register_gsp();
void register_y2r();
void register_dsp();
void register_cecd();
void register_uds();
void register_frd();
void register_offline();
void register_soc();
void register_ldr_ro();

namespace {
// a service the game asked for that has no implementation yet
struct Placeholder : Service {
    using Service::Service;
    void handle(Request &req) override { unimplemented(*this, req); }
};

std::map<std::string, std::shared_ptr<Service>> &instances() {
    static std::map<std::string, std::shared_ptr<Service>> i;
    return i;
}

void register_all() {
    static bool done = false;
    if (done) return;
    done = true;
    register_service({"srv:"}, make_srv());
    register_apt();
    register_stubs();
    register_fs();
    register_cfg();
    register_hid();
    register_ptm();
    register_gsp();
    register_y2r();
    register_dsp();
    register_cecd();
    register_uds();
    register_frd();
    register_offline();
    register_soc();
    register_ldr_ro();
}
} // namespace

void unimplemented(const Service &s, const Request &req) {
    std::string args;
    for (uint32_t i = 0; i < std::min<uint32_t>(req.normal_count(), 6); i++) {
        char buf[16];
        std::snprintf(buf, sizeof buf, " %08x", req.arg(int(i)));
        args += buf;
    }
    fatal("service %s: command %#06x (header %08x) not implemented; args:%s (lr=%08x)", s.name.c_str(), req.id(),
          req.header(), args.c_str(), req.ctx->r[14]);
}

std::shared_ptr<Service> find_port(const std::string &name) {
    if (name == "srv:") return get_service("srv:");
    if (name == "err:f") {
        static auto errf = make_errf();
        return errf;
    }
    return nullptr;
}

void register_service(std::initializer_list<const char *> names, std::shared_ptr<Service> service) {
    for (const char *n : names) instances()[n] = service;
}

std::shared_ptr<Service> get_service(const std::string &name) {
    register_all();
    auto &inst = instances()[name];
    if (!inst) {
        LOG("service %s has no implementation yet; any call to it will stop", name.c_str());
        inst = std::make_shared<Placeholder>(name);
    }
    return inst;
}

uint32_t Request::static_buffer_size(uint32_t id) const {
    if (!ctx || id >= 16) return 0;
    uint64_t desc_addr = uint64_t(ctx->tls) + 0x180u + uint64_t(id) * 8u;
    if (desc_addr + 8u > (uint64_t(1) << 32) || !mem::is_committed(mem::page_down(uint32_t(desc_addr)))) return 0;
    return mem::read32(uint32_t(desc_addr)) >> 14;
}

void Request::push_static_buffer(Response &r, uint32_t id, const void *data, uint32_t size) {
    if (!ctx || id >= 16) {
        r.push(2);
        r.push(0);
        return;
    }
    uint64_t desc_addr = uint64_t(ctx->tls) + 0x180u + uint64_t(id) * 8u;
    if (desc_addr + 8u > (uint64_t(1) << 32) || !mem::is_committed(mem::page_down(uint32_t(desc_addr)))) {
        r.push((id << 10) | 2);
        r.push(0);
        return;
    }
    uint32_t cap = static_buffer_size(id);
    uint32_t dest = mem::read32(uint32_t(desc_addr) + 4u);
    uint32_t n = (data && dest) ? std::min(size, cap) : 0;
    if (n && uint64_t(dest) + n <= (uint64_t(1) << 32)) {
        for (uint64_t p = mem::page_down(dest); p < uint64_t(dest) + n; p += mem::PAGE) {
            if (!mem::is_committed(uint32_t(p))) {
                n = 0;
                break;
            }
        }
        if (n) std::memcpy(mem::ptr(dest), data, n);
    } else {
        n = 0;
    }
    r.push((n << 14) | (id << 10) | 2);
    r.push(dest);
}

// ---- savestates ----

namespace {
struct ServiceTable {
    std::map<const Service *, int32_t> ids;
    std::vector<std::shared_ptr<Service>> list;
};

std::map<std::string, std::shared_ptr<Service> (*)()> &dynamic_factories() {
    static std::map<std::string, std::shared_ptr<Service> (*)()> f;
    return f;
}

// the name a registered service goes by in savestates (its first in name order)
std::string registered_name(const Service *s) {
    if (s == find_port("err:f").get()) return "err:f";
    for (auto &[n, inst] : instances())
        if (inst.get() == s) return n;
    return "";
}
} // namespace

void register_dynamic(const char *kind, std::shared_ptr<Service> (*make)()) { dynamic_factories()[kind] = make; }

void services_begin(state::Io &io) {
    register_all();
    io.services = new ServiceTable;
}

void services_end(state::Io &io) {
    delete static_cast<ServiceTable *>(io.services);
    io.services = nullptr;
}

void service_ref(state::Io &io, std::shared_ptr<Service> &s) {
    auto *tab = static_cast<ServiceTable *>(io.services);
    if (!tab) return io.fail("no service table");
    // 0: none, 1: registered (name), 2: dynamic seen before (number), 3: dynamic, new (kind, state)
    uint8_t how = 0;
    std::string text;
    int32_t id = -1;
    if (io.saving() && s) {
        if (const char *kind = s->dynamic_kind()) {
            auto it = tab->ids.find(s.get());
            if (it != tab->ids.end()) {
                how = 2, id = it->second;
            } else {
                how = 3, text = kind, id = int32_t(tab->list.size());
                tab->ids[s.get()] = id;
                tab->list.push_back(s);
            }
        } else {
            how = 1, text = registered_name(s.get());
            if (text.empty()) return io.fail("service " + s->name + " has no name to be found by");
        }
    }
    io.value(how);
    if (how == 1 || how == 3) io.string(text);
    if (how >= 2) io.value(id);
    if (!io.ok()) return;
    if (how == 3) {
        if (io.loading()) {
            auto f = dynamic_factories().find(text);
            if (f == dynamic_factories().end()) return io.fail("unknown kind of service " + text);
            if (id != int32_t(tab->list.size())) return io.fail("services out of step");
            s = f->second();
            tab->list.push_back(s);
        }
        s->state(io);
        return;
    }
    if (!io.loading()) return;
    if (how == 0) {
        s = nullptr;
    } else if (how == 1) {
        s = text == "err:f" ? find_port("err:f") : get_service(text);
    } else if (how == 2) {
        if (id < 0 || size_t(id) >= tab->list.size()) return io.fail("services out of step");
        s = tab->list[size_t(id)];
    } else {
        io.fail("bad service reference");
    }
}

void services_state(state::Io &io) {
    io.section("SERV");
    register_all();
    // each registered service once (several names may share one), in name order
    std::vector<std::pair<std::string, std::shared_ptr<Service>>> unique;
    for (auto &[n, inst] : instances()) {
        if (!inst || std::any_of(unique.begin(), unique.end(), [&](auto &u) { return u.second == inst; })) continue;
        unique.emplace_back(n, inst);
    }
    unique.emplace_back("err:f", find_port("err:f"));
    uint32_t count = uint32_t(unique.size());
    io.value(count);
    if (io.loading() && count != unique.size()) return io.fail("another set of services");
    for (auto &[n, inst] : unique) {
        std::string name = n;
        io.string(name);
        if (io.loading() && name != n) return io.fail("service " + name + " is not in its place");
        inst->state(io);
        if (!io.ok()) return;
    }
}

void handle_request(std::unique_lock<std::mutex> &lk, Ctx *ctx, Service &service) {
    Request req{reinterpret_cast<uint32_t *>(mem::ptr(ctx->tls + 0x80)), ctx, &lk, {}};
    std::memcpy(req.in, req.cmd, sizeof req.in);
    LOG_IPC("%s cmd %#06x (header %08x)", service.name.c_str(), req.id(), req.header());
    service.handle(req);
}

} // namespace hle
