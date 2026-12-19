// CRO modules: loading, rebasing and linking, as ldr:ro does it.
//
// Copyright (c) 2026 NassCT. Ported from Zakuro (fearkov, MIT; zakuro-core/src/cro/mod.rs and
// services/ldr_ro.rs), see THIRD_PARTY.md.
#include "cro.h"
#include "state_io.h"

#include "game_code.h"
#include "log.h"
#include "memory.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace cro {
namespace {

// header fields
constexpr uint32_t MAGIC = 0x080, NAME_OFFSET = 0x084, NEXT_CRO = 0x088, PREVIOUS_CRO = 0x08C, FIXED_SIZE = 0x098,
                   ON_UNRESOLVED = 0x0AC, CODE_OFFSET = 0x0B0, CODE_SIZE = 0x0B4, MODULE_NAME = 0x0C0,
                   SEGMENT_TABLE = 0x0C8, SEGMENT_NUM = 0x0CC, EXPORT_NAMED = 0x0D0, EXPORT_NAMED_NUM = 0x0D4,
                   EXPORT_INDEXED = 0x0D8, EXPORT_INDEXED_NUM = 0x0DC, IMPORT_MODULE = 0x0F0,
                   IMPORT_MODULE_NUM = 0x0F4, EXTERNAL_RELOCATION = 0x0F8, EXTERNAL_RELOCATION_NUM = 0x0FC,
                   IMPORT_NAMED = 0x100, IMPORT_NAMED_NUM = 0x104, IMPORT_INDEXED = 0x108,
                   IMPORT_ANONYMOUS = 0x110, STATIC_ANONYMOUS = 0x120, INTERNAL_RELOCATION = 0x128,
                   INTERNAL_RELOCATION_NUM = 0x12C, STATIC_RELOCATION = 0x130, HEADER_SIZE = 0x138;
// the header's (offset, size) pairs from the code on hold file offsets that become addresses
constexpr uint32_t FIRST_REBASED = CODE_OFFSET, LAST_REBASED = STATIC_RELOCATION;

constexpr uint32_t SEGMENT_ENTRY = 12, RELOCATION_ENTRY = 12, IMPORT_MODULE_ENTRY = 20;
enum SegmentKind : uint32_t { CODE = 0, RODATA = 1, DATA = 2, BSS = 3 };

constexpr uint32_t RESULT_NOT_LOADED = 0xD9012402; // the buffer isn't a valid CRO

uint32_t r32(uint32_t a) { return mem::read32(a); }
void w32(uint32_t a, uint32_t v) { mem::write32(a, v); }
uint8_t r8(uint32_t a) { return *mem::ptr(a); }
void w8(uint32_t a, uint8_t v) { *mem::ptr(a) = v; }
uint32_t field(uint32_t base, uint32_t f) { return r32(base + f); }
void set_field(uint32_t base, uint32_t f, uint32_t v) { w32(base + f, v); }

bool range_committed(uint32_t addr, uint32_t size) {
    if (!size) return true;
    uint64_t end = uint64_t(addr) + uint64_t(size);
    if (end > (uint64_t(1) << 32)) return false;
    for (uint64_t page = mem::page_down(addr); page < end; page += mem::PAGE)
        if (!mem::is_committed(uint32_t(page))) return false;
    return true;
}

std::string read_string(uint32_t a) {
    if (!a) return {};
    std::string s;
    for (uint32_t i = 0; i < 512; i++) {
        if (uint64_t(a) + i >= (uint64_t(1) << 32)) break;
        uint32_t p = a + i;
        if (!mem::is_committed(mem::page_down(p))) break;
        char c = char(r8(p));
        if (!c) break;
        s += c;
    }
    return s;
}

struct Segment {
    uint32_t offset, size, kind;
};

bool segment(uint32_t base, uint32_t index, Segment *out) {
    if (index >= field(base, SEGMENT_NUM)) return false;
    uint32_t table = field(base, SEGMENT_TABLE);
    uint64_t e64 = uint64_t(table) + uint64_t(index) * SEGMENT_ENTRY;
    if (e64 + SEGMENT_ENTRY > (uint64_t(1) << 32)) return false;
    uint32_t e = uint32_t(e64);
    if (!range_committed(e, SEGMENT_ENTRY)) return false;
    *out = {r32(e), r32(e + 4), r32(e + 8)};
    return true;
}

void set_segment(uint32_t base, uint32_t index, const Segment &s) {
    uint32_t table = field(base, SEGMENT_TABLE);
    uint64_t e64 = uint64_t(table) + uint64_t(index) * SEGMENT_ENTRY;
    if (e64 + SEGMENT_ENTRY > (uint64_t(1) << 32)) return;
    uint32_t e = uint32_t(e64);
    if (!range_committed(e, SEGMENT_ENTRY)) return;
    w32(e, s.offset), w32(e + 4, s.size), w32(e + 8, s.kind);
}

// a segment tag (segment index in the low 4 bits, offset in the rest) to an address; 0 if invalid
uint32_t tag_address(uint32_t base, uint32_t tag) {
    Segment s;
    if (!segment(base, tag & 0xF, &s) || (tag >> 4) >= s.size) return 0;
    return s.offset + (tag >> 4);
}

// relocation types: 2, 10, 38 store an address, 3 an address relative to the word itself, 42 PREL31
void apply_relocation(uint32_t target, uint8_t kind, uint32_t addend, uint32_t symbol, uint32_t target_final) {
    if (!range_committed(target, 4)) {
        LOG("cro: relocation targets unmapped %08x", target);
        return;
    }
    switch (kind) {
    case 0: break;
    case 2:
    case 10:
    case 38: w32(target, symbol + addend); break;
    case 3: w32(target, symbol + addend - target_final); break;
    case 42: {
        uint32_t orig = r32(target);
        w32(target, (orig & 0x80000000u) | ((symbol + addend - target_final) & 0x7FFFFFFFu));
        break;
    }
    default: LOG("cro: relocation type %u is not implemented", kind);
    }
}

bool relocation_writes_word(uint8_t kind) {
    return kind == 2 || kind == 3 || kind == 10 || kind == 38 || kind == 42;
}

void apply_external_target(uint32_t base, uint32_t tag, uint8_t kind, uint32_t addend, uint32_t symbol,
                           uint32_t old_data) {
    Segment s{};
    uint32_t off = tag >> 4;
    if (!segment(base, tag & 0xF, &s) || s.size < 4 || off > s.size - 4) return;
    if (uint64_t(s.offset) + uint64_t(off) + 4 > (uint64_t(1) << 32)) return;
    uint32_t final_addr = s.offset + off;
    if (s.kind == DATA && old_data) {
        if (uint64_t(old_data) + uint64_t(off) + 4 > (uint64_t(1) << 32)) return;
        // During LoadCRO, the game copies .data out of the CRO buffer afterwards, so patch the
        // in-buffer .data image (and mirror the patched word to `data` if already committed).
        apply_relocation(old_data + off, kind, addend, symbol, final_addr);
        if (relocation_writes_word(kind) && final_addr != old_data + off && range_committed(old_data + off, 4) &&
            range_committed(final_addr, 4))
            w32(final_addr, r32(old_data + off));
    } else {
        apply_relocation(final_addr, kind, addend, symbol, final_addr);
    }
}

// a batch of external relocations (one imported symbol's uses), all pointed at `symbol`
void apply_batch(uint32_t base, uint32_t batch, uint32_t symbol, bool resolved, uint32_t old_data = 0) {
    if (!batch || !range_committed(batch, RELOCATION_ENTRY)) return;
    for (uint32_t count = 0;; count++) {
        uint64_t a64 = uint64_t(batch) + uint64_t(count) * RELOCATION_ENTRY;
        if (a64 + RELOCATION_ENTRY > (uint64_t(1) << 32)) break;
        uint32_t a = uint32_t(a64);
        if (!range_committed(a, RELOCATION_ENTRY)) break;
        apply_external_target(base, r32(a), r8(a + 4), r32(a + 8), symbol, old_data);
        if (r8(a + 5)) break;
        if (count >= 0x10000) {
            LOG("cro: relocation batch at %08x has no end", batch);
            break;
        }
    }
    w8(batch + 6, resolved ? 1 : 0); // the first entry says whether the batch is resolved
}
bool batch_resolved(uint32_t batch) { return batch && range_committed(batch + 6, 1) && r8(batch + 6) != 0; }

uint32_t unresolved_symbol(uint32_t base) { return tag_address(base, field(base, ON_UNRESOLVED)); }

struct Module {
    std::string name;
    uint32_t base = 0, size = 0;
    uint32_t orig_data_offset = 0;
    std::map<std::string, uint32_t> exports;
    std::vector<uint32_t> indexed_exports;
    std::vector<uint32_t> segments;
    bool auto_link = true;
    bool linked = true;
    bool exports_named = true;
};

// a module running from its own memory (a copy of the buffer the game loaded it into)
struct Copy {
    uint32_t buffer, committed, fixed;
};

struct Loader {
    uint32_t crs = 0;
    std::vector<Module> modules; // the static module first
    std::map<uint32_t, Copy> copies;
};
Loader &loader() {
    static Loader l;
    return l;
}

// the recompiled code of the loaded modules, by where it runs (read without the kernel lock by
// indirect calls, so it has its own)
struct Running {
    uint32_t start, end, base;
    const RecompModule *code;
};
std::shared_mutex running_lock;
std::vector<Running> running;
std::atomic<uint64_t> running_code_gen{1};

std::mutex active_modules_lock;
std::vector<std::string> active_module_names;
std::atomic<uint64_t> active_modules_gen{0};
std::atomic<ModuleLoadedCallback> module_loaded_cb{nullptr};

void publish_active_modules(const Loader &l) {
    std::vector<std::string> names;
    names.reserve(l.modules.size());
    for (const Module &m : l.modules) {
        if (m.linked && (!l.crs || m.base != l.crs) && !m.name.empty()) names.push_back(m.name);
    }
    {
        std::lock_guard lk(active_modules_lock);
        active_module_names = std::move(names);
    }
    active_modules_gen.fetch_add(1, std::memory_order_release);
}

void place_code(const std::string &name, uint32_t base, uint32_t size) {
    const RecompModule *mods = game_code::cro_modules();
    size_t n = game_code::cro_module_count();
    const RecompModule *code = nullptr;
    for (size_t i = 0; i < n; i++)
        if (mods[i].name && name == mods[i].name) code = &mods[i];
    if (!code) {
        LOG("cro: no recompiled code for module %s; calls into it will stop", name.c_str());
        return;
    }
    if (code->code_end > size) LOG("cro: module %s is smaller than the one recompiled", name.c_str());
    std::unique_lock lk(running_lock);
    *code->base = base;
    running.push_back({base + code->code_start, base + code->code_end, base, code});
    running_code_gen.fetch_add(1, std::memory_order_release);
    LOG("cro: %s at %08x (%zu recompiled functions)", name.c_str(), base, code->function_count);
}

void remove_code(uint32_t base) {
    std::unique_lock lk(running_lock);
    running.erase(std::remove_if(running.begin(), running.end(), [&](const Running &r) { return r.base == base; }),
                  running.end());
    running_code_gen.fetch_add(1, std::memory_order_release);
}

// the lists the game walks: the static module's next field heads the auto-linked modules, its
// previous field the others; a list's head keeps its tail in its previous field
void link_in(uint32_t crs, uint32_t base, bool auto_link) {
    if (!crs || !base || !range_committed(crs, HEADER_SIZE) || !range_committed(base, HEADER_SIZE)) return;
    if (field(base, PREVIOUS_CRO) != 0) return; // already linked into a CRS list
    uint32_t head_field = auto_link ? NEXT_CRO : PREVIOUS_CRO;
    uint32_t head = field(crs, head_field);
    if (!head) {
        set_field(crs, head_field, base);
        set_field(base, PREVIOUS_CRO, base);
    } else {
        uint32_t tail = field(head, PREVIOUS_CRO);
        set_field(tail, NEXT_CRO, base);
        set_field(base, PREVIOUS_CRO, tail);
        set_field(head, PREVIOUS_CRO, base);
    }
    set_field(base, NEXT_CRO, 0);
}

void link_out(uint32_t crs, uint32_t base) {
    if (!crs || !base || !range_committed(crs, HEADER_SIZE) || !range_committed(base, HEADER_SIZE)) return;
    uint32_t next = field(base, NEXT_CRO), previous = field(base, PREVIOUS_CRO);
    if (!previous) return; // in no list
    const uint32_t heads[] = {NEXT_CRO, PREVIOUS_CRO};
    uint32_t head_field = 0;
    for (uint32_t h : heads)
        if (field(crs, h) == base) head_field = h;
    if (head_field) {
        if (next) set_field(next, PREVIOUS_CRO, previous);
        set_field(crs, head_field, next);
    } else if (next) {
        set_field(previous, NEXT_CRO, next);
        set_field(next, PREVIOUS_CRO, previous);
    } else {
        set_field(previous, NEXT_CRO, 0);
        for (uint32_t h : heads) {
            uint32_t head = field(crs, h);
            if (head && field(head, PREVIOUS_CRO) == base) set_field(head, PREVIOUS_CRO, previous);
        }
    }
    set_field(base, NEXT_CRO, 0);
    set_field(base, PREVIOUS_CRO, 0);
}

// adds (or takes back) `base` to the words at `offsets` of each entry of a table
void move_table(uint32_t base, uint32_t table_field, uint32_t entry_size, std::initializer_list<uint32_t> offsets,
                bool forward) {
    uint32_t table = field(base, table_field), count = field(base, table_field + 4);
    if (!table || !count) return;
    for (uint32_t i = 0; i < count; i++) {
        uint64_t row = uint64_t(table) + uint64_t(i) * entry_size;
        if (row + entry_size > (uint64_t(1) << 32) || !range_committed(uint32_t(row), entry_size)) break;
        for (uint32_t o : offsets) {
            uint32_t a = uint32_t(row) + o, v = r32(a);
            if (v) w32(a, forward ? v + base : v - base);
        }
    }
}

struct PointerTable {
    uint32_t field, entry;
    std::initializer_list<uint32_t> offsets;
};
const PointerTable POINTER_TABLES[] = {
    {EXPORT_NAMED, 8, {0}},     {IMPORT_MODULE, IMPORT_MODULE_ENTRY, {0, 4, 12}}, {IMPORT_NAMED, 8, {0, 4}},
    {IMPORT_INDEXED, 8, {4}},   {IMPORT_ANONYMOUS, 8, {4}},
};

void apply_internal_relocations(uint32_t base, uint32_t old_data) {
    uint32_t table = field(base, INTERNAL_RELOCATION), count = field(base, INTERNAL_RELOCATION_NUM);
    for (uint32_t i = 0; i < count; i++) {
        uint64_t e64 = uint64_t(table) + uint64_t(i) * RELOCATION_ENTRY;
        if (e64 + RELOCATION_ENTRY > (uint64_t(1) << 32)) break;
        uint32_t e = uint32_t(e64);
        if (!range_committed(e, RELOCATION_ENTRY)) break;
        uint32_t tag = r32(e);
        uint32_t off = tag >> 4;
        Segment target, symbol;
        if (!segment(base, tag & 0xF, &target) || target.size < 4 || off > target.size - 4) continue;
        if (!segment(base, r8(e + 5), &symbol)) continue;
        if (uint64_t(target.offset) + uint64_t(off) + 4 > (uint64_t(1) << 32)) continue;
        uint32_t final_addr = target.offset + off;
        uint8_t kind = r8(e + 4);
        uint32_t addend = r32(e + 8);
        if (target.kind == DATA && old_data) {
            if (uint64_t(old_data) + uint64_t(off) + 4 > (uint64_t(1) << 32)) continue;
            // the data segment is still in the module's memory: the game copies it out afterwards
            apply_relocation(old_data + off, kind, addend, symbol.offset, final_addr);
            if (relocation_writes_word(kind) && final_addr != old_data + off && range_committed(old_data + off, 4) &&
                range_committed(final_addr, 4))
                w32(final_addr, r32(old_data + off));
        } else {
            apply_relocation(final_addr, kind, addend, symbol.offset, final_addr);
        }
    }
}

bool validate_table_range(uint32_t base, uint32_t size, uint32_t table_off, uint32_t count, uint32_t entry_size) {
    if (!count) return true;
    if (!table_off || count > 0x100000u) return false;
    uint64_t bytes = uint64_t(count) * uint64_t(entry_size);
    if (uint64_t(table_off) + bytes > size) return false;
    if (uint64_t(base) + uint64_t(table_off) + bytes > (uint64_t(1) << 32)) return false;
    return range_committed(base + table_off, uint32_t(bytes));
}

// turns the module's stored offsets into addresses and applies its internal relocations.
// Validates header, segments, and pointer/relocation tables before mutating any bytes so a
// failure leaves the buffer 100% intact.
bool rebase(uint32_t base, uint32_t size, uint32_t data, uint32_t data_size, uint32_t bss, uint32_t bss_size,
            bool is_static, uint32_t *orig_data_offset = nullptr, uint32_t *out_old_data = nullptr) {
    if (size < HEADER_SIZE || !range_committed(base, HEADER_SIZE)) return false;
    if (std::memcmp(mem::ptr(base + MAGIC), "CRO0", 4) && std::memcmp(mem::ptr(base + MAGIC), "CRS0", 4)) return false;

    auto valid_rel_offset = [&](uint32_t v) {
        return v == 0 || (v <= size && uint64_t(base) + uint64_t(v) < (uint64_t(1) << 32));
    };
    if (!valid_rel_offset(field(base, NAME_OFFSET))) return false;
    for (uint32_t f = FIRST_REBASED; f <= LAST_REBASED; f += 8) {
        if (!valid_rel_offset(field(base, f))) return false;
    }

    uint32_t seg_table = field(base, SEGMENT_TABLE);
    uint32_t seg_num = field(base, SEGMENT_NUM);
    if (seg_num > 0) {
        if (seg_num > 64 || !validate_table_range(base, size, seg_table, seg_num, SEGMENT_ENTRY)) return false;
    }

    if (!is_static) {
        for (uint32_t i = 0; i < seg_num; i++) {
            uint32_t e = base + seg_table + i * SEGMENT_ENTRY;
            Segment s{r32(e), r32(e + 4), r32(e + 8)};
            if (s.kind == DATA && s.size) {
                if (!data || s.size > data_size) {
                    LOG("cro: data segment of %#x bytes, but %#x given", s.size, data_size);
                    return false;
                }
                if (uint64_t(data) + uint64_t(s.size) > (uint64_t(1) << 32)) return false;
                if (uint64_t(s.offset) + uint64_t(s.size) > size) {
                    LOG("cro: data segment %#x+%#x exceeds module size %#x", s.offset, s.size, size);
                    return false;
                }
            } else if (s.kind == BSS && s.size) {
                if (!bss || s.size > bss_size) {
                    LOG("cro: BSS of %#x bytes, but %#x given", s.size, bss_size);
                    return false;
                }
                if (uint64_t(bss) + uint64_t(s.size) > (uint64_t(1) << 32)) return false;
            } else if (s.kind != BSS && (s.offset || s.size)) {
                if (uint64_t(s.offset) + uint64_t(s.size) > size) return false;
                if (uint64_t(base) + uint64_t(s.offset) + uint64_t(s.size) > (uint64_t(1) << 32)) return false;
            }
        }
    }

    // Pre-validate every table before modifying any header or table entry.
    for (const PointerTable &t : POINTER_TABLES) {
        uint32_t tbl = field(base, t.field), cnt = field(base, t.field + 4);
        if (!validate_table_range(base, size, tbl, cnt, t.entry)) return false;
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t row = base + tbl + i * t.entry;
            for (uint32_t o : t.offsets) {
                if (!valid_rel_offset(r32(row + o))) return false;
            }
        }
    }
    if (!validate_table_range(base, size, field(base, EXPORT_INDEXED), field(base, EXPORT_INDEXED_NUM), 4))
        return false;
    if (!validate_table_range(base, size, field(base, EXTERNAL_RELOCATION), field(base, EXTERNAL_RELOCATION_NUM),
                              RELOCATION_ENTRY))
        return false;
    if (!validate_table_range(base, size, field(base, INTERNAL_RELOCATION), field(base, INTERNAL_RELOCATION_NUM),
                              RELOCATION_ENTRY))
        return false;

    if (uint32_t name = field(base, NAME_OFFSET)) set_field(base, NAME_OFFSET, name + base);
    for (uint32_t f = FIRST_REBASED; f <= LAST_REBASED; f += 8)
        if (uint32_t v = field(base, f)) set_field(base, f, v + base);

    uint32_t old_data = 0;
    for (uint32_t i = 0; i < seg_num && !is_static; i++) {
        Segment s{};
        if (!segment(base, i, &s)) break;
        if (s.kind == DATA && s.size) {
            if (orig_data_offset) *orig_data_offset = s.offset;
            old_data = s.offset + base;
            s.offset = data;
        } else if (s.kind == BSS && s.size) {
            s.offset = bss;
        } else if (s.offset) {
            s.offset += base;
        }
        set_segment(base, i, s);
    }
    if (out_old_data) *out_old_data = old_data;
    for (const PointerTable &t : POINTER_TABLES) move_table(base, t.field, t.entry, t.offsets, true);
    apply_internal_relocations(base, old_data);
    return true;
}

// a fresh module's imports all point at its own handler for unresolved symbols
void reset_imports(uint32_t base, uint32_t old_data = 0) {
    uint32_t unresolved = unresolved_symbol(base);
    uint32_t table = field(base, EXTERNAL_RELOCATION), count = field(base, EXTERNAL_RELOCATION_NUM);
    for (uint32_t i = 0; i < count; i++) {
        uint64_t e64 = uint64_t(table) + uint64_t(i) * RELOCATION_ENTRY;
        if (e64 + RELOCATION_ENTRY > (uint64_t(1) << 32)) break;
        uint32_t e = uint32_t(e64);
        if (!range_committed(e, RELOCATION_ENTRY)) break;
        if (unresolved) apply_external_target(base, r32(e), r8(e + 4), r32(e + 8), unresolved, old_data);
        w8(e + 6, 0);
    }
}

// drops the tables the fix level says aren't needed any more; returns the size left
uint32_t fix(uint32_t base, uint32_t size, uint32_t level) {
    static const uint32_t ENTRY_SIZES[15] = {1, SEGMENT_ENTRY, 8, 4, 1, 8, IMPORT_MODULE_ENTRY, RELOCATION_ENTRY,
                                             8, 8, 8, 1, 8, RELOCATION_ENTRY, RELOCATION_ENTRY};
    static const uint32_t BARRIERS[4] = {HEADER_SIZE, STATIC_ANONYMOUS, IMPORT_MODULE, EXPORT_NAMED};
    if (level == 0 || level > 3) return 0;
    uint32_t barrier = BARRIERS[level];
    uint32_t end = field(base, CODE_OFFSET) + field(base, CODE_SIZE);
    uint32_t f = MODULE_NAME;
    for (uint32_t entry : ENTRY_SIZES) {
        uint32_t table = field(base, f), count = field(base, f + 4);
        if (f < barrier) {
            if (count) end = std::max(end, table + count * entry);
        } else {
            set_field(base, f + 4, 0);
        }
        f += 8;
    }
    uint32_t fixed = end >= base ? std::min(uint32_t(mem::page_up(end - base)), size) : size;
    for (uint32_t g = barrier; g <= STATIC_RELOCATION; g += 8) set_field(base, g, base + fixed);
    set_field(base, FIXED_SIZE, fixed);
    return fixed;
}

Module describe(uint32_t base, uint32_t size, bool auto_link) {
    Module m;
    m.base = base, m.size = size, m.auto_link = auto_link, m.linked = true, m.exports_named = auto_link;
    m.name = read_string(field(base, MODULE_NAME));
    for (uint32_t i = 0, t = field(base, EXPORT_NAMED), n = field(base, EXPORT_NAMED_NUM); i < n; i++) {
        uint32_t e = t + i * 8;
        if (!range_committed(e, 8)) break;
        if (uint32_t a = tag_address(base, r32(e + 4))) m.exports[read_string(r32(e))] = a;
    }
    for (uint32_t i = 0, t = field(base, EXPORT_INDEXED), n = field(base, EXPORT_INDEXED_NUM); i < n; i++) {
        uint32_t e = t + i * 4;
        if (!range_committed(e, 4)) break;
        m.indexed_exports.push_back(tag_address(base, r32(e)));
    }
    for (uint32_t i = 0, n = field(base, SEGMENT_NUM); i < n; i++) {
        Segment s{};
        if (!segment(base, i, &s)) break;
        m.segments.push_back(s.offset);
    }
    return m;
}

// a symbol by name, in linked modules whose named exports are active (the static module first)
uint32_t find_symbol(const std::string &name) {
    for (const Module &m : loader().modules)
        if (m.linked && m.exports_named)
            if (auto it = m.exports.find(name); it != m.exports.end()) return it->second;
    return 0;
}

const Module *module_named(const std::string &name) {
    for (const Module &m : loader().modules)
        if (m.linked && m.name == name) return &m;
    return nullptr;
}

// links what `base` imports from `from` (by index and anonymously)
void import_from(uint32_t base, uint32_t entry, const Module &from, uint32_t old_data = 0) {
    if (!range_committed(entry, IMPORT_MODULE_ENTRY)) return;
    uint32_t indexed = r32(entry + 4), indexed_n = r32(entry + 8);
    uint32_t anonymous = r32(entry + 12), anonymous_n = r32(entry + 16);
    for (uint32_t j = 0; j < indexed_n; j++) {
        uint32_t e = indexed + j * 8;
        if (!range_committed(e, 8)) break;
        uint32_t index = r32(e), batch = r32(e + 4);
        if (!batch || batch_resolved(batch) || index >= from.indexed_exports.size()) continue;
        apply_batch(base, batch, from.indexed_exports[index], true, old_data);
    }
    for (uint32_t j = 0; j < anonymous_n; j++) {
        uint32_t e = anonymous + j * 8;
        if (!range_committed(e, 8)) break;
        uint32_t tag = r32(e), batch = r32(e + 4);
        if (!batch || batch_resolved(batch) || (tag & 0xF) >= from.segments.size()) continue;
        apply_batch(base, batch, from.segments[tag & 0xF] + (tag >> 4), true, old_data);
    }
}

// links a module's imports against what's loaded
void link_imports(uint32_t base, uint32_t old_data = 0) {
    for (uint32_t i = 0, t = field(base, IMPORT_NAMED), n = field(base, IMPORT_NAMED_NUM); i < n; i++) {
        uint32_t e = t + i * 8;
        if (!range_committed(e, 8)) break;
        uint32_t batch = r32(e + 4);
        if (!batch || batch_resolved(batch)) continue;
        std::string name = read_string(r32(e));
        // as ldr:ro does: a module's __aeabi_atexit is the static module's nnroAeabiAtexit_, which
        // runs its destructors when it unloads (Inazuma Eleven 3's loader thread outlives its module)
        uint32_t found = name == "__aeabi_atexit" ? find_symbol("nnroAeabiAtexit_") : 0;
        if (!found) found = find_symbol(name);
        if (found) apply_batch(base, batch, found, true, old_data);
    }
    for (uint32_t i = 0, t = field(base, IMPORT_MODULE), n = field(base, IMPORT_MODULE_NUM); i < n; i++) {
        uint32_t e = t + i * IMPORT_MODULE_ENTRY;
        if (!range_committed(e, IMPORT_MODULE_ENTRY)) break;
        if (const Module *from = module_named(read_string(r32(e)))) import_from(base, e, *from, old_data);
    }
}

// links the loaded modules' imports that `added` provides
void link_exports(const Module &added, bool export_named) {
    for (const Module &m : loader().modules) {
        if (m.base == added.base || !m.linked) continue;
        if (export_named) {
            for (uint32_t i = 0, t = field(m.base, IMPORT_NAMED), n = field(m.base, IMPORT_NAMED_NUM); i < n; i++) {
                uint32_t e = t + i * 8;
                if (!range_committed(e, 8)) break;
                uint32_t batch = r32(e + 4);
                if (!batch || batch_resolved(batch)) continue;
                std::string name = read_string(r32(e));
                if (auto it = added.exports.find(name); it != added.exports.end())
                    apply_batch(m.base, batch, it->second, true);
            }
        }
        for (uint32_t i = 0, t = field(m.base, IMPORT_MODULE), n = field(m.base, IMPORT_MODULE_NUM); i < n; i++) {
            uint32_t e = t + i * IMPORT_MODULE_ENTRY;
            if (!range_committed(e, IMPORT_MODULE_ENTRY)) break;
            if (read_string(r32(e)) == added.name) import_from(m.base, e, added);
        }
    }
}

void unlink_dependents(const Module &gone) {
    for (const Module &m : loader().modules) {
        if (m.base == gone.base || !m.linked) continue;
        uint32_t unresolved = unresolved_symbol(m.base);
        auto reset = [&](uint32_t batch) {
            if (batch && batch_resolved(batch)) apply_batch(m.base, batch, unresolved, false);
        };
        if (gone.exports_named) {
            for (uint32_t i = 0, t = field(m.base, IMPORT_NAMED), n = field(m.base, IMPORT_NAMED_NUM); i < n; i++) {
                uint32_t e = t + i * 8;
                if (!range_committed(e, 8)) break;
                if (gone.exports.count(read_string(r32(e)))) reset(r32(e + 4));
            }
        }
        for (uint32_t i = 0, t = field(m.base, IMPORT_MODULE), n = field(m.base, IMPORT_MODULE_NUM); i < n; i++) {
            uint32_t e = t + i * IMPORT_MODULE_ENTRY;
            if (!range_committed(e, IMPORT_MODULE_ENTRY)) break;
            if (read_string(r32(e)) != gone.name) continue;
            uint32_t indexed = r32(e + 4), indexed_n = r32(e + 8);
            uint32_t anonymous = r32(e + 12), anonymous_n = r32(e + 16);
            for (uint32_t j = 0; j < indexed_n; j++) {
                if (!range_committed(indexed + j * 8, 8)) break;
                reset(r32(indexed + j * 8 + 4));
            }
            for (uint32_t j = 0; j < anonymous_n; j++) {
                if (!range_committed(anonymous + j * 8, 8)) break;
                reset(r32(anonymous + j * 8 + 4));
            }
        }
    }
}

void relink_remaining_imports(uint32_t exclude_base) {
    for (const Module &m : loader().modules) {
        if (m.base != exclude_base && m.linked) link_imports(m.base);
    }
}

// puts a module back as its file has it (offsets, not addresses), as ldr:ro hands it back
void unrebase(uint32_t base, uint32_t orig_data_offset) {
    for (const PointerTable &t : POINTER_TABLES) move_table(base, t.field, t.entry, t.offsets, false);
    for (uint32_t i = 0, n = field(base, SEGMENT_NUM); i < n; i++) {
        Segment s{};
        if (!segment(base, i, &s)) break;
        if (s.kind == BSS) s.offset = 0;
        else if (s.kind == DATA && s.size) s.offset = orig_data_offset;
        else s.offset = s.offset ? s.offset - base : 0;
        set_segment(base, i, s);
    }
    if (uint32_t name = field(base, NAME_OFFSET)) set_field(base, NAME_OFFSET, name - base);
    for (uint32_t f = FIRST_REBASED; f <= LAST_REBASED; f += 8)
        if (uint32_t v = field(base, f)) set_field(base, f, v - base);
    set_field(base, FIXED_SIZE, 0);
}

bool module_loaded_at(uint32_t base) {
    const Loader &l = loader();
    return std::any_of(l.modules.begin(), l.modules.end(), [&](const Module &m) { return m.base == base; });
}

// gives a module its own memory at the address the game runs it from, a copy of its buffer.
// ldr:ro takes the buffer's pages from the game while the module is loaded, so what the game
// later writes to that memory (another module) must not reach this one
uint32_t copy_in(uint32_t address, uint32_t buffer, uint32_t size, bool *created_copy) {
    *created_copy = false;
    if (size < HEADER_SIZE || !range_committed(buffer, size)) return 0;
    if (!address || address == buffer) return buffer;
    if ((address % mem::PAGE) != 0) return 0;
    Loader &l = loader();
    uint64_t committed64 = mem::page_up(size);
    if (!committed64 || uint64_t(address) + committed64 > (uint64_t(1) << 32)) return 0;
    uint32_t committed = uint32_t(committed64);
    uint64_t end = uint64_t(address) + committed;
    for (const auto &[existing_base, c] : l.copies) {
        uint64_t existing_end = uint64_t(existing_base) + c.committed;
        if (uint64_t(existing_base) < end && uint64_t(address) < existing_end) return 0;
    }
    for (uint64_t page = address; page < end; page += mem::PAGE) {
        if (mem::is_committed(uint32_t(page))) return 0;
    }
    mem::commit(address, committed);
    std::memmove(mem::ptr(address), mem::ptr(buffer), size);
    l.copies[address] = {buffer, committed, size};
    *created_copy = true;
    return address;
}

void discard_copy(uint32_t address, bool created_copy) {
    if (!created_copy) return;
    Loader &l = loader();
    auto it = l.copies.find(address);
    if (it != l.copies.end()) {
        mem::decommit(address, it->second.committed);
        l.copies.erase(it);
    }
}

} // namespace

RecompFn lookup(uint32_t addr) {
    std::shared_lock lk(running_lock);
    for (const Running &r : running) {
        if (addr < r.start || addr >= r.end) continue;
        uint32_t off = addr - r.base;
        const RecompEntry *b = r.code->functions, *e = b + r.code->function_count;
        auto it = std::lower_bound(b, e, off, [](const RecompEntry &x, uint32_t a) { return x.addr < a; });
        return it != e && it->addr == off ? it->fn : nullptr;
    }
    return nullptr;
}

std::vector<std::string> loaded_modules() {
    std::lock_guard lk(active_modules_lock);
    return active_module_names;
}

uint64_t module_generation() { return active_modules_gen.load(std::memory_order_acquire); }

uint64_t code_generation() { return running_code_gen.load(std::memory_order_acquire); }

void set_module_loaded_callback(ModuleLoadedCallback cb) {
    module_loaded_cb.store(cb, std::memory_order_release);
}

uint32_t initialize(uint32_t buffer, uint32_t size, uint32_t address) {
    bool created_copy = false;
    uint32_t base = copy_in(address, buffer, size, &created_copy);
    if (!base) return RESULT_NOT_LOADED;
    if (!rebase(base, size, 0, 0, 0, 0, true)) {
        discard_copy(base, created_copy);
        return RESULT_NOT_LOADED;
    }
    reset_imports(base);
    set_field(base, NEXT_CRO, 0);
    set_field(base, PREVIOUS_CRO, 0);
    Loader &l = loader();
    l.crs = base;
    l.modules.clear();
    l.modules.push_back(describe(base, size, true));
    running_code_gen.fetch_add(1, std::memory_order_release);
    publish_active_modules(l);
    LOG("ldr:ro: static module at %08x exports %zu symbols", base, l.modules[0].exports.size());
    return 0;
}

uint32_t load(uint32_t buffer, uint32_t address, uint32_t size, uint32_t data, uint32_t data_size, uint32_t bss,
              uint32_t bss_size, bool auto_link, uint32_t fix_level, uint32_t *fixed_size) {
    if (fix_level > 3) return RESULT_NOT_LOADED;
    Loader &l = loader();
    bool created_copy = false;
    uint32_t base = copy_in(address, buffer, size, &created_copy);
    if (!base || module_loaded_at(base)) {
        discard_copy(base, created_copy);
        LOG("ldr:ro: the buffer at %08x is not a CRO it can load", buffer);
        return RESULT_NOT_LOADED;
    }
    uint32_t orig_data_offset = 0, old_data = 0;
    if (!rebase(base, size, data, data_size, bss, bss_size, false, &orig_data_offset, &old_data)) {
        discard_copy(base, created_copy);
        LOG("ldr:ro: the buffer at %08x is not a CRO it can load", buffer);
        return RESULT_NOT_LOADED;
    }
    reset_imports(base, old_data);
    Module mod = describe(base, size, auto_link);
    mod.orig_data_offset = orig_data_offset;
    l.modules.push_back(std::move(mod));
    Module added = l.modules.back();
    set_field(base, NEXT_CRO, 0);
    set_field(base, PREVIOUS_CRO, 0);
    if (l.crs) link_in(l.crs, base, auto_link);
    link_imports(base, old_data);
    link_exports(added, auto_link);
    uint32_t fixed = fix(base, size, fix_level);
    if (fixed_size) *fixed_size = fixed;
    // the game copies the module's (relocated) data out of its buffer: on the console the buffer
    // and the module are the same memory by now
    if (auto it = l.copies.find(base); it != l.copies.end()) {
        std::memmove(mem::ptr(it->second.buffer), mem::ptr(base), size);
        uint32_t keep = uint32_t(mem::page_up(fixed ? fixed : size));
        if (keep < it->second.committed) {
            mem::decommit(base + keep, it->second.committed - keep);
            it->second.committed = keep;
        }
        it->second.fixed = fixed ? fixed : size;
    }
    place_code(added.name, base, size);
    publish_active_modules(l);
    if (ModuleLoadedCallback cb = module_loaded_cb.load(std::memory_order_acquire); cb && !added.name.empty()) {
        cb(added.name);
    }
    LOG("ldr:ro: loaded %s at %08x (data %08x, bss %08x, fixed %#x)", added.name.c_str(), base, data, bss, fixed);
    return 0;
}

uint32_t link(uint32_t address) {
    Loader &l = loader();
    auto it = std::find_if(l.modules.begin(), l.modules.end(), [&](const Module &m) { return m.base == address; });
    if (it == l.modules.end() || (l.crs && it->base == l.crs)) return RESULT_NOT_LOADED;
    const bool was_linked = it->linked;
    it->linked = true;
    it->exports_named = true;
    Module target = *it;
    if (!was_linked && l.crs) link_in(l.crs, target.base, target.auto_link);
    link_imports(target.base);
    // Explicit LinkCRO always publishes named exports, including for auto_link=false modules
    // (e.g. IE3 loads ina_menu / ina_main3ogre with auto_link=0 and then invokes LinkCRO).
    link_exports(target, true);
    publish_active_modules(l);
    if (ModuleLoadedCallback cb = module_loaded_cb.load(std::memory_order_acquire); cb && !target.name.empty()) {
        cb(target.name);
    }
    return 0;
}

uint32_t unlink(uint32_t address) {
    Loader &l = loader();
    auto it = std::find_if(l.modules.begin(), l.modules.end(), [&](const Module &m) { return m.base == address; });
    if (it == l.modules.end() || (l.crs && it->base == l.crs)) return RESULT_NOT_LOADED;
    if (!it->linked) return 0;
    Module target = *it;
    it->linked = false;
    it->exports_named = false;
    if (l.crs) link_out(l.crs, target.base);
    unlink_dependents(target);
    relink_remaining_imports(target.base);
    reset_imports(target.base);
    publish_active_modules(l);
    return 0;
}

uint32_t unload(uint32_t address) {
    Loader &l = loader();
    auto it = std::find_if(l.modules.begin(), l.modules.end(), [&](const Module &m) { return m.base == address; });
    if (it == l.modules.end() || (l.crs && it->base == l.crs)) return 0;
    Module gone = *it;
    l.modules.erase(it);
    remove_code(address);
    publish_active_modules(l);
    LOG("ldr:ro: unloaded %s", gone.name.c_str());
    if (gone.linked) {
        unlink_dependents(gone);
        relink_remaining_imports(address);
    }
    if (l.crs) link_out(l.crs, address);
    unrebase(address, gone.orig_data_offset);
    // hands the module back to the game in its buffer, and lets its memory go
    if (auto c = l.copies.find(address); c != l.copies.end()) {
        uint32_t copy_len = std::min(c->second.fixed, c->second.committed);
        if (range_committed(c->second.buffer, copy_len) && range_committed(address, copy_len))
            std::memmove(mem::ptr(c->second.buffer), mem::ptr(address), copy_len);
        mem::decommit(address, c->second.committed);
        l.copies.erase(c);
    }
    return 0;
}

void reset_for_test() {
    Loader &l = loader();
    for (const auto &[addr, c] : l.copies) mem::decommit(addr, c.committed);
    l.copies.clear();
    l.modules.clear();
    l.crs = 0;
    {
        std::unique_lock lk(running_lock);
        running.clear();
        running_code_gen.fetch_add(1, std::memory_order_release);
    }
    publish_active_modules(l);
}

void state(state::Io &io) {
    io.section("CRO ");
    Loader &l = loader();
    io.value(l.crs);
    uint64_t n = l.modules.size();
    io.value(n);
    if (io.loading()) {
        if (n > 4096) return io.fail("too many modules");
        l.modules.assign(size_t(n), Module{});
    }
    for (Module &m : l.modules) {
        io.string(m.name);
        io.value(m.base);
        io.value(m.size);
        io.value(m.orig_data_offset);
        uint64_t e = m.exports.size();
        io.value(e);
        if (io.saving()) {
            for (auto &[name, addr] : m.exports) {
                std::string nm = name;
                uint32_t a = addr;
                io.string(nm);
                io.value(a);
            }
        } else {
            m.exports.clear();
            for (uint64_t i = 0; i < e && io.ok(); i++) {
                std::string nm;
                uint32_t a = 0;
                io.string(nm);
                io.value(a);
                m.exports[nm] = a;
            }
        }
        io.vector(m.indexed_exports);
        io.vector(m.segments);
        io.flag(m.auto_link);
        io.flag(m.linked);
        io.flag(m.exports_named);
    }
    io.map(l.copies);
    // where the recompiled code of each module runs: by the module's name
    std::unique_lock lk(running_lock);
    n = running.size();
    io.value(n);
    if (io.loading()) {
        if (n > 4096) return io.fail("too many modules");
        running.clear();
    }
    const RecompModule *mods = game_code::cro_modules();
    const size_t count = game_code::cro_module_count();
    for (uint64_t i = 0; i < n && io.ok(); i++) {
        Running r{};
        std::string name;
        if (io.saving()) {
            r = running[size_t(i)];
            name = r.code && r.code->name ? r.code->name : "";
        }
        io.value(r.start);
        io.value(r.end);
        io.value(r.base);
        io.string(name);
        if (!io.loading() || !io.ok()) continue;
        for (size_t k = 0; k < count && !r.code; k++)
            if (mods[k].name && name == mods[k].name) r.code = &mods[k];
        if (!r.code) return io.fail("no recompiled code for module " + name);
        *r.code->base = r.base;
        running.push_back(r);
    }
    if (io.loading()) {
        running_code_gen.fetch_add(1, std::memory_order_release);
        lk.unlock();
        publish_active_modules(l);
    }
}

} // namespace cro
