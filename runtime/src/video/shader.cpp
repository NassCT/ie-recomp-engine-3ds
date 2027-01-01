// PICA200 vertex shader interpreter with per-program pre-decoded instruction cache.
//
// Vertex programs are uploaded by the game at run time through GPU registers, so they are
// pre-decoded once per upload and executed per vertex. Semantics follow the hardware (3dbrew,
// Citra): 0 * inf = 0, MIN/MAX pick the second operand on NaN, LOOP increments aL by an unsigned byte.
#include "internal.h"

#include "log.h"
#include "simd4.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace pica {
namespace {

// 0 * anything is 0 on the PICA, including 0 * inf
inline float mul(float a, float b) {
    float r = a * b;
    if (r != r) [[unlikely]] {
        if (a == a && b == b) r = 0.0f;
    }
    return r;
}

// LITP's limits. std::fmax(-0.0f, 0.0f) may give either zero, and compilers do not give the same one in run_shader and
// run_shader_block: here it is always +0. A NaN gives the lower limit, as std::fmax does.
inline float positive(float x) { return x > 0.0f ? x : 0.0f; }
inline float exponent(float x) { return x > -127.9961f ? (x < 127.9961f ? x : 127.9961f) : -127.9961f; }

inline bool compare(float a, float b, uint32_t op) {
    switch (op) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return a < b;
    case 3: return a <= b;
    case 4: return a > b;
    case 5: return a >= b;
    default: return true;
    }
}

struct Frame {
    uint32_t final_pc, return_pc, loop_pc;
    uint8_t repeat, increment;
    bool loop;
};

struct DecodedInsn {
    uint8_t op;
    uint8_t dest;
    uint8_t s1, s2, s3;
    uint8_t idx1, idx2, idx3;
    uint8_t mask;
    uint8_t sw1[4], sw2[4], sw3[4];
    uint16_t flags;
    uint8_t num; // also cmp_op0/cond_op for flow/cmp
    uint8_t aux; // u_idx / cmp_op1 / cond bits
    uint16_t dst;
};

constexpr uint16_t F_ARITH = 1u << 0;
constexpr uint16_t F_NEG1 = 1u << 1;
constexpr uint16_t F_NEG2 = 1u << 2;
constexpr uint16_t F_NEG3 = 1u << 3;
constexpr uint16_t F_HAS_S2 = 1u << 4;
constexpr uint16_t F_IDENT1 = 1u << 5;
constexpr uint16_t F_IDENT2 = 1u << 6;
constexpr uint16_t F_IDENT3 = 1u << 7;
constexpr uint16_t F_FAST_S1_U = 1u << 8;
constexpr uint16_t F_FAST_S2_U = 1u << 9;

inline DecodedInsn decode_insn(uint32_t ins, const uint32_t swizzle_table[128]) {
    DecodedInsn d{};
    const uint32_t op = ins >> 26;
    d.op = uint8_t(op);
    if (op < 0x20 || op >= 0x2E) {
        d.flags = F_ARITH;
        uint32_t desc;
        if (op >= 0x30) {
            desc = swizzle_table[ins & 0x1F];
            const uint8_t idx = uint8_t((ins >> 22) & 3);
            d.dest = uint8_t((ins >> 24) & 0x1F);
            d.s1 = uint8_t((ins >> 17) & 0x1F);
            if (op >= 0x38) {
                d.s2 = uint8_t((ins >> 10) & 0x7F);
                d.s3 = uint8_t((ins >> 5) & 0x1F);
                d.idx2 = idx;
            } else {
                d.s2 = uint8_t((ins >> 12) & 0x1F);
                d.s3 = uint8_t((ins >> 5) & 0x7F);
                d.idx3 = idx;
            }
            d.flags |= F_HAS_S2;
        } else {
            desc = swizzle_table[ins & 0x7F];
            const uint8_t idx = uint8_t((ins >> 19) & 3);
            d.dest = uint8_t((ins >> 21) & 0x1F);
            if (op >= 0x18 && op <= 0x1B) {
                d.s1 = uint8_t((ins >> 14) & 0x1F);
                d.s2 = uint8_t((ins >> 7) & 0x7F);
                d.idx2 = idx;
            } else {
                d.s1 = uint8_t((ins >> 12) & 0x7F);
                d.s2 = uint8_t((ins >> 7) & 0x1F);
                d.idx1 = idx;
            }
            if (op == 0x00 || op == 0x01 || op == 0x02 || op == 0x03 || op == 0x04 || op == 0x08 || op == 0x09 ||
                op == 0x0A || op == 0x0C || op == 0x0D || (op >= 0x18 && op <= 0x1B) || op == 0x2E || op == 0x2F) {
                d.flags |= F_HAS_S2;
            }
        }
        d.mask = uint8_t(desc & 0xF);
        if ((desc >> 4) & 1) d.flags |= F_NEG1;
        if ((desc >> 13) & 1) d.flags |= F_NEG2;
        if ((desc >> 22) & 1) d.flags |= F_NEG3;
        const uint32_t sel1 = (desc >> 5) & 0xFF;
        const uint32_t sel2 = (desc >> 14) & 0xFF;
        const uint32_t sel3 = (desc >> 23) & 0xFF;
        if (!(d.flags & F_NEG1) && sel1 == 0x1Bu) d.flags |= F_IDENT1;
        if (!(d.flags & F_NEG2) && sel2 == 0x1Bu) d.flags |= F_IDENT2;
        if (!(d.flags & F_NEG3) && sel3 == 0x1Bu) d.flags |= F_IDENT3;
        if (d.idx1 == 0 && d.s1 >= 0x20 && d.s1 < 0x80) d.flags |= F_FAST_S1_U;
        if (d.idx2 == 0 && d.s2 >= 0x20 && d.s2 < 0x80) d.flags |= F_FAST_S2_U;
        for (int i = 0; i < 4; ++i) {
            const int sh = 2 * (3 - i);
            d.sw1[i] = uint8_t((sel1 >> sh) & 3);
            d.sw2[i] = uint8_t((sel2 >> sh) & 3);
            d.sw3[i] = uint8_t((sel3 >> sh) & 3);
        }
        // CMP condition operators
        d.num = uint8_t((ins >> 24) & 7);
        d.aux = uint8_t((ins >> 21) & 7);
    } else {
        d.num = uint8_t(ins & 0xFF);
        d.dst = uint16_t((ins >> 10) & 0xFFF);
        // Pack bits 22..25 (u_idx for IFU/CALLU/JMPU/LOOP, or cond_op/ref0/ref1 for IFC/CALLC/JMPC/BREAKC)
        d.aux = uint8_t((ins >> 22) & 0xF);
    }
    return d;
}

// The programs decoded lately. A game sets another one before many of its draws and comes back to the same few: each keeps
// what it was made from, and only one not seen lately is decoded, its instructions whose word changed.
struct Program {
    DecodedInsn insns[4096];
    uint32_t code[4096];
    uint32_t swizzle[128];
    bool any = false;
    uint64_t used = 0;
};
Program g_programs[8];
Program *g_program = g_programs; // the one of g_decoded_version
uint32_t g_decoded_version = 0;
uint64_t g_uses = 0;

bool same_program(const Program &p, const ShaderSetup &s) {
    return p.any && std::memcmp(p.swizzle, s.swizzle, sizeof p.swizzle) == 0 && std::memcmp(p.code, s.code, sizeof p.code) == 0;
}

} // namespace

void prepare_shader(const ShaderSetup &s) {
    if (&s != &vs) return;
    if (g_decoded_version == s.code_version) return;
    g_decoded_version = s.code_version;
    Program *oldest = g_programs;
    for (Program &p : g_programs) {
        if (same_program(p, s)) {
            p.used = ++g_uses;
            g_program = &p;
            return;
        }
        if (p.used < oldest->used) oldest = &p;
    }
    Program &p = *oldest;
    // a changed operand descriptor can change any instruction: then everything is decoded again
    const bool all = !p.any || std::memcmp(p.swizzle, s.swizzle, sizeof p.swizzle) != 0;
    for (uint32_t pc = 0; pc < 4096; ++pc) {
        if (!all && p.code[pc] == s.code[pc]) continue;
        p.insns[pc] = decode_insn(s.code[pc], s.swizzle);
        p.code[pc] = s.code[pc];
    }
    std::memcpy(p.swizzle, s.swizzle, sizeof p.swizzle);
    p.any = true;
    p.used = ++g_uses;
    g_program = &p;
}

void run_shader(const ShaderSetup &s, uint32_t entry, const Vec4 in[16], Vec4 out[16]) {
    const bool use_cache = (&s == &vs && g_decoded_version == s.code_version);
    // Initialize temporary registers with w=1 (homogeneous default); shaders such as IE3's 2D
    // portrait pipeline write r14.xyz / r15.xyz and then apply DP4 with 4x4 matrices.
    Vec4 tmp[16];
    for (Vec4 &t : tmp) t = {{0.0f, 0.0f, 0.0f, 1.0f}};
    int32_t addr[4] = {0, 0, 0, 0}; // [0]=0 (no index), [1]=a0.x, [2]=a0.y, [3]=aL
    bool cond[2] = {false, false};
    Frame stack[16];
    int sp = 0;
    uint32_t pc = entry;
    static const Vec4 ones = {{1, 1, 1, 1}};

    auto source = [&](uint32_t reg, uint32_t idx_sel) -> const Vec4 & {
        if (reg < 0x10) return in[reg];
        if (reg < 0x20) return tmp[reg - 0x10];
        const int32_t index = int32_t(reg - 0x20) + addr[idx_sel];
        return (uint32_t(index) < 96u) ? s.f[index] : ones;
    };
    auto eval_cond = [&](uint8_t aux) {
        const bool x = bool((aux >> 3) & 1) == cond[0];
        const bool y = bool((aux >> 2) & 1) == cond[1];
        switch (aux & 3) {
        case 0: return x || y;
        case 1: return x && y;
        case 2: return x;
        default: return y;
        }
    };
    auto push = [&](Frame f) {
        if (sp < 16) stack[sp++] = f;
    };

    for (int steps = 0; steps < 0x40000; steps++) {
        while (sp > 0 && pc == stack[sp - 1].final_pc) {
            Frame &f = stack[sp - 1];
            if (f.loop) {
                addr[3] += f.increment;
                if (f.repeat-- == 0) {
                    pc = f.return_pc;
                    sp--;
                } else {
                    pc = f.loop_pc;
                }
            } else {
                pc = f.return_pc;
                sp--;
            }
        }
        DecodedInsn local_insn;
        const DecodedInsn &di = use_cache ? g_program->insns[pc & 4095] : (local_insn = decode_insn(s.code[pc & 4095], s.swizzle));

        if (di.flags & F_ARITH) {
            const uint32_t mask = di.mask;
            const Vec4 &v1 = (di.flags & F_FAST_S1_U) ? s.f[di.s1 - 0x20] : source(di.s1, di.idx1);
            Vec4 a_buf;
            const Vec4 *ap;
            if (di.flags & F_IDENT1) {
                ap = &v1;
            } else {
                if (di.flags & F_NEG1) {
                    a_buf = {{-v1[di.sw1[0]], -v1[di.sw1[1]], -v1[di.sw1[2]], -v1[di.sw1[3]]}};
                } else {
                    a_buf = {{v1[di.sw1[0]], v1[di.sw1[1]], v1[di.sw1[2]], v1[di.sw1[3]]}};
                }
                ap = &a_buf;
            }
            const Vec4 &a = *ap;

            Vec4 b_buf{};
            const Vec4 *bp = &b_buf;
            if (di.flags & F_HAS_S2) {
                const Vec4 &v2 = (di.flags & F_FAST_S2_U) ? s.f[di.s2 - 0x20] : source(di.s2, di.idx2);
                if (di.flags & F_IDENT2) {
                    bp = &v2;
                } else if (di.flags & F_NEG2) {
                    b_buf = {{-v2[di.sw2[0]], -v2[di.sw2[1]], -v2[di.sw2[2]], -v2[di.sw2[3]]}};
                } else {
                    b_buf = {{v2[di.sw2[0]], v2[di.sw2[1]], v2[di.sw2[2]], v2[di.sw2[3]]}};
                }
            }
            const Vec4 &b = *bp;

            Vec4 &dst_reg = di.dest < 0x10 ? out[di.dest] : tmp[di.dest - 0x10];
            auto write_scalar = [&](float d) {
                if (mask == 0xF) {
                    dst_reg = {{d, d, d, d}};
                } else {
                    if (mask & 8) dst_reg[0] = d;
                    if (mask & 4) dst_reg[1] = d;
                    if (mask & 2) dst_reg[2] = d;
                    if (mask & 1) dst_reg[3] = d;
                }
            };
            auto write_vec = [&](const Vec4 &r) {
                if (mask == 0xF) {
                    dst_reg = r;
                } else {
                    if (mask & 8) dst_reg[0] = r[0];
                    if (mask & 4) dst_reg[1] = r[1];
                    if (mask & 2) dst_reg[2] = r[2];
                    if (mask & 1) dst_reg[3] = r[3];
                }
            };

            switch (di.op) {
            case 0x00: // ADD
                if (mask == 0xF) {
                    dst_reg = {{a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]}};
                } else {
                    if (mask & 8) dst_reg[0] = a[0] + b[0];
                    if (mask & 4) dst_reg[1] = a[1] + b[1];
                    if (mask & 2) dst_reg[2] = a[2] + b[2];
                    if (mask & 1) dst_reg[3] = a[3] + b[3];
                }
                break;
            case 0x01: // DP3
                if (mask) write_scalar(mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]));
                break;
            case 0x02: // DP4
                if (mask) write_scalar(mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]) + mul(a[3], b[3]));
                break;
            case 0x03: // DPH
            case 0x18: // DPHI
                if (mask) write_scalar(mul(a[0], b[0]) + mul(a[1], b[1]) + mul(a[2], b[2]) + b[3]);
                break;
            case 0x04: // DST
            case 0x19: // DSTI
                if (mask) write_vec({{1.0f, mul(a[1], b[1]), a[2], b[3]}});
                break;
            case 0x05: // EX2
                if (mask) write_scalar(std::exp2(a[0]));
                break;
            case 0x06: // LG2
                if (mask) write_scalar(std::log2(a[0]));
                break;
            case 0x07: // LITP: clamp inputs for a lighting power computation
                if (mask)
                    write_vec({{positive(a[0]), exponent(a[1]), 0.0f, positive(a[3])}});
                cond[0] = a[0] >= 0.0f, cond[1] = a[3] >= 0.0f;
                break;
            case 0x08: // MUL
                if (mask == 0xF) {
                    dst_reg = {{mul(a[0], b[0]), mul(a[1], b[1]), mul(a[2], b[2]), mul(a[3], b[3])}};
                } else {
                    if (mask & 8) dst_reg[0] = mul(a[0], b[0]);
                    if (mask & 4) dst_reg[1] = mul(a[1], b[1]);
                    if (mask & 2) dst_reg[2] = mul(a[2], b[2]);
                    if (mask & 1) dst_reg[3] = mul(a[3], b[3]);
                }
                break;
            case 0x09: // SGE
            case 0x1A: // SGEI
                if (mask)
                    write_vec({{a[0] >= b[0] ? 1.0f : 0.0f, a[1] >= b[1] ? 1.0f : 0.0f, a[2] >= b[2] ? 1.0f : 0.0f,
                                a[3] >= b[3] ? 1.0f : 0.0f}});
                break;
            case 0x0A: // SLT
            case 0x1B: // SLTI
                if (mask)
                    write_vec({{a[0] < b[0] ? 1.0f : 0.0f, a[1] < b[1] ? 1.0f : 0.0f, a[2] < b[2] ? 1.0f : 0.0f,
                                a[3] < b[3] ? 1.0f : 0.0f}});
                break;
            case 0x0B: // FLR
                if (mask) write_vec({{std::floor(a[0]), std::floor(a[1]), std::floor(a[2]), std::floor(a[3])}});
                break;
            case 0x0C: // MAX
                if (mask)
                    write_vec({{a[0] > b[0] ? a[0] : b[0], a[1] > b[1] ? a[1] : b[1], a[2] > b[2] ? a[2] : b[2],
                                a[3] > b[3] ? a[3] : b[3]}});
                break;
            case 0x0D: // MIN
                if (mask)
                    write_vec({{a[0] < b[0] ? a[0] : b[0], a[1] < b[1] ? a[1] : b[1], a[2] < b[2] ? a[2] : b[2],
                                a[3] < b[3] ? a[3] : b[3]}});
                break;
            case 0x0E: // RCP
                if (mask) write_scalar(1.0f / a[0]);
                break;
            case 0x0F: // RSQ
                if (mask) write_scalar(1.0f / std::sqrt(a[0]));
                break;
            case 0x12: // MOVA
                if (mask & 8) addr[1] = std::isfinite(a[0]) ? int32_t(std::clamp(a[0], -128.0f, 127.0f)) : 0;
                if (mask & 4) addr[2] = std::isfinite(a[1]) ? int32_t(std::clamp(a[1], -128.0f, 127.0f)) : 0;
                break;
            case 0x13: // MOV
                if (mask) write_vec(a);
                break;
            case 0x2E:
            case 0x2F: // CMP
                cond[0] = compare(a[0], b[0], di.num);
                cond[1] = compare(a[1], b[1], di.aux);
                break;
            default:
                if (di.op >= 0x30) { // MAD / MADI
                    if (mask) {
                        const Vec4 &v3 = source(di.s3, di.idx3);
                        Vec4 r;
                        if (di.flags & F_IDENT3) {
                            r = {{mul(a[0], b[0]) + v3[0], mul(a[1], b[1]) + v3[1], mul(a[2], b[2]) + v3[2],
                                  mul(a[3], b[3]) + v3[3]}};
                        } else if (di.flags & F_NEG3) {
                            r = {{mul(a[0], b[0]) - v3[di.sw3[0]], mul(a[1], b[1]) - v3[di.sw3[1]],
                                  mul(a[2], b[2]) - v3[di.sw3[2]], mul(a[3], b[3]) - v3[di.sw3[3]]}};
                        } else {
                            r = {{mul(a[0], b[0]) + v3[di.sw3[0]], mul(a[1], b[1]) + v3[di.sw3[1]],
                                  mul(a[2], b[2]) + v3[di.sw3[2]], mul(a[3], b[3]) + v3[di.sw3[3]]}};
                        }
                        write_vec(r);
                    }
                } else {
                    static bool warned;
                    if (!warned) LOG("pica: unknown shader opcode %#x at %#x", di.op, pc);
                    warned = true;
                }
            }
            pc++;
            continue;
        }

        // flow control
        const uint32_t num = di.num, dst = di.dst;
        switch (di.op) {
        case 0x22: // END
            return;
        case 0x20: // BREAK
        case 0x23: // BREAKC
            if (di.op == 0x20 || eval_cond(di.aux)) {
                int k = sp - 1;
                while (k >= 0 && !stack[k].loop) k--;
                if (k >= 0) {
                    pc = stack[k].return_pc;
                    sp = k;
                    continue;
                }
            }
            break;
        case 0x24: // CALL
        case 0x25: // CALLC
        case 0x26: // CALLU
            if (di.op == 0x24 || (di.op == 0x25 && eval_cond(di.aux)) || (di.op == 0x26 && ((s.b >> di.aux) & 1))) {
                push({dst + num, pc + 1, 0, 0, 0, false});
                pc = dst;
                continue;
            }
            break;
        case 0x27:   // IFU
        case 0x28: { // IFC
            const bool taken = di.op == 0x27 ? bool((s.b >> di.aux) & 1) : eval_cond(di.aux);
            if (taken) {
                push({dst, dst + num, 0, 0, 0, false});
                pc++;
            } else {
                push({dst + num, dst + num, 0, 0, 0, false});
                pc = dst;
            }
            continue;
        }
        case 0x29: { // LOOP: body is pc+1..dst inclusive, run i.x + 1 times
            const uint8_t *iu = s.i[di.aux & 3];
            addr[3] = iu[1];
            push({dst + 1, dst + 1, pc + 1, iu[0], iu[2], true});
            pc++;
            continue;
        }
        case 0x2C: // JMPC
            if (eval_cond(di.aux)) {
                pc = dst;
                continue;
            }
            break;
        case 0x2D: // JMPU: jumps when the bool uniform differs from bit 0 of NUM
            if (((s.b >> di.aux) & 1) == !(num & 1)) {
                pc = dst;
                continue;
            }
            break;
        default: // NOP, EMIT, SETEMIT (geometry shaders only)
            break;
        }
        pc++;
    }
    static bool warned;
    if (!warned) LOG("pica: vertex shader at %#x did not reach END", entry);
    warned = true;
}

// ---- the same program on a block of vertices ----
//
// A register component is a row of floats, one a vertex, so a swizzle costs nothing and an instruction is looked up once
// for the whole block. The vertices must go the same way through the program; where a test of their own values sends them
// apart (rare: the games' programs branch on uniforms), it gives up, and shade_all tries fewer of them.

namespace {

using simd::F4;

// a register component, from the block's first vertex: one value a vertex, or (step 0) the same four for all
struct Row {
    const float *p;
    size_t step;
    F4 at(int group) const { return simd::load(p + size_t(group) * step); }
};

struct Components {
    int count;
    uint8_t c[4];
};
constexpr std::array<Components, 16> components_of() { // x is the mask's high bit
    std::array<Components, 16> t{};
    for (uint32_t mask = 0; mask < 16; mask++)
        for (uint8_t c = 0; c < 4; c++)
            if (mask & (8u >> c)) t[mask].c[t[mask].count++] = c;
    return t;
}
constexpr std::array<Components, 16> COMPONENTS = components_of();

using Register = float[4][SHADER_BLOCK];

// f(a, b, c) for N components. All of a group is read before any of it is written: a source may be the destination.
template <int N, class F>
inline void each_n(const uint8_t *comp, const Row a[4], const Row b[4], const Row c[4], float *const d[4], int groups, F &&f) {
    for (int g = 0; g < groups; g++) {
        F4 r[N];
        for (int k = 0; k < N; k++) r[k] = f(a[comp[k]].at(g), b[comp[k]].at(g), c[comp[k]].at(g));
        for (int k = 0; k < N; k++) simd::store(d[comp[k]] + 4 * g, r[k]);
    }
}
template <class F>
inline void each_component(uint32_t mask, const Row a[4], const Row b[4], const Row c[4], float *const d[4], int groups, F &&f) {
    const Components &m = COMPONENTS[mask & 0xF];
    switch (m.count) {
    case 1: return each_n<1>(m.c, a, b, c, d, groups, f);
    case 2: return each_n<2>(m.c, a, b, c, d, groups, f);
    case 3: return each_n<3>(m.c, a, b, c, d, groups, f);
    case 4: return each_n<4>(m.c, a, b, c, d, groups, f);
    default: return;
    }
}

// one value f(group), written to every component asked for
template <class F> inline void one_value(uint32_t mask, float *const d[4], int groups, F &&f) {
    const Components &m = COMPONENTS[mask & 0xF];
    for (int g = 0; g < groups; g++) {
        const F4 r = f(g);
        for (int k = 0; k < m.count; k++) simd::store(d[m.c[k]] + 4 * g, r);
    }
}

// The PICA's product (0 * infinity is 0) only differs from the processor's where that one is a NaN: checked on the result.
inline F4 product_sum(F4 a, F4 b, F4 c, bool minus) {
    const F4 r = minus ? a * b - c : a * b + c;
    if (simd::any_nan(r)) [[unlikely]] return minus ? simd::times(a, b) - c : simd::times(a, b) + c;
    return r;
}
inline F4 product(F4 a, F4 b) {
    const F4 r = a * b;
    if (simd::any_nan(r)) [[unlikely]] return simd::times(a, b);
    return r;
}
template <int N> inline F4 dot(const Row a[4], const Row b[4], int g) {
    F4 r = a[0].at(g) * b[0].at(g);
    for (int c = 1; c < N; c++) r = r + a[c].at(g) * b[c].at(g);
    if (simd::any_nan(r)) [[unlikely]] {
        r = simd::times(a[0].at(g), b[0].at(g));
        for (int c = 1; c < N; c++) r = r + simd::times(a[c].at(g), b[c].at(g));
    }
    return r;
}

inline F4 each_lane(F4 a, float (*f)(float)) {
    float v[4];
    simd::store(v, a);
    for (float &x : v) x = f(x);
    return simd::load(v);
}

// what an instruction reads from, for a block
struct Sources {
    const ShaderSetup &s;
    const ShaderRegisters &in;
    size_t from; // of the block's first vertex, in the rows of `in`
    int groups;
    alignas(16) Register tmp[16];
    int32_t addr[2][SHADER_BLOCK] = {}; // a0.x and a0.y of each vertex
    bool addr_same[2] = {true, true};
    int32_t loop = 0; // aL

    Sources(const ShaderSetup &setup, const ShaderRegisters &inputs, int first, int count)
        : s(setup), in(inputs), from(size_t(4 * first)), groups(count) {
        const F4 zero = simd::splat(0.0f), one = simd::splat(1.0f);
        for (Register &t : tmp)
            for (int c = 0; c < 4; c++)
                for (int g = 0; g < groups; g++) simd::store(t[c] + 4 * g, c == 3 ? one : zero);
    }
};
struct Scratch {
    alignas(16) float v[4][SHADER_BLOCK];
};

// A source's components, swizzled; at least those of `need`. Not in line: the loop below calls it from everywhere, and
// is run for draws of four vertices as well.
#if defined(_MSC_VER) && !defined(__clang__)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void read_source(const Sources &x, uint32_t reg, uint32_t idx, const uint8_t sw[4], bool negative, uint32_t need, Scratch &hold,
                 Row r[4]) {
    using namespace simd;
    const Components &m = COMPONENTS[need & 0xF];
    if (reg < 0x20) {
        const float(*v)[SHADER_BLOCK] = reg < 0x10 ? x.in.v[reg] : x.tmp[reg - 0x10];
        const size_t from = reg < 0x10 ? x.from : 0;
        for (int c = 0; c < 4; c++) r[c] = {v[sw[c]] + from, 4};
    } else {
        const auto uniform = [&](int32_t index) -> const float * {
            static const float ones[4] = {1, 1, 1, 1};
            return uint32_t(index) < 96u ? x.s.f[index].v : ones;
        };
        const int32_t base = int32_t(reg) - 0x20;
        const int a = idx == 1 || idx == 2 ? int(idx) - 1 : -1;
        if (a < 0 || x.addr_same[a]) {
            const float *u = uniform(base + (a >= 0 ? x.addr[a][0] : idx == 3 ? x.loop : 0));
            for (int c = 0; c < 4; c++) {
                store(hold.v[c], splat(negative ? -u[sw[c]] : u[sw[c]]));
                r[c] = {hold.v[c], 0};
            }
            return;
        }
        for (int g = 0; g < x.groups; g++) {
            F4 v[4];
            for (int k = 0; k < 4; k++) v[k] = load(uniform(base + x.addr[a][4 * g + k]));
            transpose(v[0], v[1], v[2], v[3]);
            for (int c = 0; c < 4; c++) store(hold.v[c] + 4 * g, v[sw[c]]);
        }
        for (int c = 0; c < 4; c++) r[c] = {hold.v[c], 4};
    }
    if (negative)
        for (int k = 0; k < m.count; k++) {
            const int c = m.c[k];
            for (int g = 0; g < x.groups; g++) store(hold.v[c] + 4 * g, negate(r[c].at(g)));
            r[c] = {hold.v[c], 4};
        }
}

// a bit a vertex
inline uint32_t compare_row(const Row &a, const Row &b, uint32_t op, int groups) {
    uint32_t bits = 0;
    for (int g = 0; g < groups; g++) {
        const F4 x = a.at(g), y = b.at(g);
        uint32_t r;
        switch (op) {
        case 0: r = simd::bits_eq(x, y); break;
        case 1: r = ~simd::bits_eq(x, y) & 0xFu; break;
        case 2: r = simd::bits_lt(x, y); break;
        case 3: r = simd::bits_le(x, y); break;
        case 4: r = simd::bits_lt(y, x); break;
        case 5: r = simd::bits_le(y, x); break;
        default: r = 0xFu;
        }
        bits |= r << (4 * g);
    }
    return bits;
}

} // namespace

bool run_shader_block(const ShaderSetup &s, uint32_t entry, const ShaderRegisters &in, ShaderRegisters &out, int first,
                      int groups) {
    using namespace simd;
    if (&s != &vs || g_decoded_version != s.code_version) return false;
    Sources x(s, in, first, groups);
    const uint32_t all = (1u << (4 * groups)) - 1u; // a bit a vertex
    uint32_t cond[2] = {0, 0};
    Frame stack[16];
    int sp = 0;
    uint32_t pc = entry;

    Scratch scratch[3];
    // 1 or 0 when the vertices agree, -1 when they do not
    const auto eval_cond = [&](uint8_t aux) {
        const uint32_t x = (aux >> 3) & 1 ? cond[0] : ~cond[0], y = (aux >> 2) & 1 ? cond[1] : ~cond[1];
        const uint32_t yes = ((aux & 3) == 0 ? x | y : (aux & 3) == 1 ? x & y : (aux & 3) == 2 ? x : y) & all;
        return yes == all ? 1 : yes == 0 ? 0 : -1;
    };
    const auto push = [&](Frame f) {
        if (sp < 16) stack[sp++] = f;
    };

    for (int steps = 0; steps < 0x40000; steps++) {
        while (sp > 0 && pc == stack[sp - 1].final_pc) {
            Frame &f = stack[sp - 1];
            if (f.loop) {
                x.loop += f.increment;
                if (f.repeat-- == 0) pc = f.return_pc, sp--;
                else pc = f.loop_pc;
            } else {
                pc = f.return_pc;
                sp--;
            }
        }
        const DecodedInsn &di = g_program->insns[pc & 4095];
        if (di.flags & F_ARITH) {
            const uint32_t mask = di.mask;
            float *d[4];
            for (int c = 0; c < 4; c++) d[c] = di.dest < 0x10 ? out.v[di.dest][c] + 4 * first : x.tmp[di.dest - 0x10][c];
            Row a[4], b[4], c3[4];
            // `need`: which components of the operands the operation reads
            const auto read_a = [&](uint32_t need) { read_source(x, di.s1, di.idx1, di.sw1, di.flags & F_NEG1, need, scratch[0], a); };
            const auto read_ab = [&](uint32_t need, uint32_t need_b) {
                read_a(need);
                read_source(x, di.s2, di.idx2, di.sw2, di.flags & F_NEG2, need_b, scratch[1], b);
            };
            const auto both = [&](auto &&f) {
                read_ab(mask, mask);
                each_component(mask, a, b, b, d, groups, [&](F4 x, F4 y, F4) { return f(x, y); });
            };
            const auto from_x = [&](auto &&f) {
                read_a(0x8);
                one_value(mask, d, groups, [&](int g) { return f(a[0].at(g)); });
            };
            switch (di.op) {
            case 0x00: both([](F4 x, F4 y) { return x + y; }); break;
            case 0x01:
                read_ab(0xE, 0xE);
                one_value(mask, d, groups, [&](int g) { return dot<3>(a, b, g); });
                break;
            case 0x02:
                read_ab(0xF, 0xF);
                one_value(mask, d, groups, [&](int g) { return dot<4>(a, b, g); });
                break;
            case 0x03:
            case 0x18:
                read_ab(0xE, 0xF);
                one_value(mask, d, groups, [&](int g) { return dot<3>(a, b, g) + b[3].at(g); });
                break;
            case 0x04:
            case 0x19:
                read_ab(0x6, 0x5);
                for (int g = 0; g < groups; g++) {
                    const F4 r[4] = {splat(1.0f), times(a[1].at(g), b[1].at(g)), a[2].at(g), b[3].at(g)};
                    for (int c = 0; c < 4; c++)
                        if (mask & (8u >> c)) store(d[c] + 4 * g, r[c]);
                }
                break;
            case 0x05: from_x([](F4 x) { return each_lane(x, [](float v) { return std::exp2(v); }); }); break;
            case 0x06: from_x([](F4 x) { return each_lane(x, [](float v) { return std::log2(v); }); }); break;
            case 0x07:
                read_a(0xD);
                {
                    const float zeros[4] = {};
                    const Row zero{zeros, 0};
                    cond[0] = compare_row(a[0], zero, 5, groups), cond[1] = compare_row(a[3], zero, 5, groups);
                }
                for (int g = 0; g < groups; g++) {
                    const F4 r[4] = {each_lane(a[0].at(g), positive), each_lane(a[1].at(g), exponent), splat(0.0f),
                                     each_lane(a[3].at(g), positive)};
                    for (int c = 0; c < 4; c++)
                        if (mask & (8u >> c)) store(d[c] + 4 * g, r[c]);
                }
                break;
            case 0x08: both([](F4 x, F4 y) { return product(x, y); }); break;
            case 0x09:
            case 0x1A: both([](F4 x, F4 y) { return one_if_ge(x, y); }); break;
            case 0x0A:
            case 0x1B: both([](F4 x, F4 y) { return one_if_lt(x, y); }); break;
            case 0x0B:
                read_a(mask);
                each_component(mask, a, a, a, d, groups, [](F4 x, F4, F4) {
                    return each_lane(x, [](float v) { return std::floor(v); });
                });
                break;
            case 0x0C: both([](F4 x, F4 y) { return most(x, y); }); break;
            case 0x0D: both([](F4 x, F4 y) { return least(x, y); }); break;
            case 0x0E: from_x([](F4 x) { return splat(1.0f) / x; }); break;
            case 0x0F: from_x([](F4 x) { return splat(1.0f) / root(x); }); break;
            case 0x12:
                read_a(mask & 0xC);
                for (int c = 0; c < 2; c++) {
                    if (!(mask & (8u >> c))) continue;
                    x.addr_same[c] = true;
                    for (int g = 0; g < groups; g++) {
                        float v[4];
                        store(v, a[c].at(g));
                        for (int k = 0; k < 4; k++) {
                            const int32_t to = std::isfinite(v[k]) ? int32_t(std::clamp(v[k], -128.0f, 127.0f)) : 0;
                            x.addr[c][4 * g + k] = to;
                            x.addr_same[c] &= to == x.addr[c][0];
                        }
                    }
                }
                break;
            case 0x13:
                read_a(mask);
                each_component(mask, a, a, a, d, groups, [](F4 x, F4, F4) { return x; });
                break;
            case 0x2E:
            case 0x2F:
                read_ab(0xC, 0xC);
                cond[0] = compare_row(a[0], b[0], di.num, groups), cond[1] = compare_row(a[1], b[1], di.aux, groups);
                break;
            default:
                if (di.op < 0x30) return false; // unknown: run_shader says so
                read_ab(mask, mask);
                read_source(x, di.s3, di.idx3, di.sw3, false, mask, scratch[2], c3);
                if (di.flags & F_NEG3)
                    each_component(mask, a, b, c3, d, groups, [](F4 x, F4 y, F4 z) { return product_sum(x, y, z, true); });
                else each_component(mask, a, b, c3, d, groups, [](F4 x, F4 y, F4 z) { return product_sum(x, y, z, false); });
            }
            pc++;
            continue;
        }

        const uint32_t num = di.num, dst = di.dst;
        switch (di.op) {
        case 0x22: return true;
        case 0x20:
        case 0x23: {
            const int yes = di.op == 0x20 ? 1 : eval_cond(di.aux);
            if (yes < 0) return false;
            if (yes) {
                int k = sp - 1;
                while (k >= 0 && !stack[k].loop) k--;
                if (k >= 0) {
                    pc = stack[k].return_pc;
                    sp = k;
                    continue;
                }
            }
            break;
        }
        case 0x24:
        case 0x25:
        case 0x26: {
            const int yes = di.op == 0x24 ? 1 : di.op == 0x25 ? eval_cond(di.aux) : (s.b >> di.aux) & 1;
            if (yes < 0) return false;
            if (yes) {
                push({dst + num, pc + 1, 0, 0, 0, false});
                pc = dst;
                continue;
            }
            break;
        }
        case 0x27:
        case 0x28: {
            const int yes = di.op == 0x27 ? (s.b >> di.aux) & 1 : eval_cond(di.aux);
            if (yes < 0) return false;
            if (yes) {
                push({dst, dst + num, 0, 0, 0, false});
                pc++;
            } else {
                push({dst + num, dst + num, 0, 0, 0, false});
                pc = dst;
            }
            continue;
        }
        case 0x29: {
            const uint8_t *iu = s.i[di.aux & 3];
            x.loop = iu[1];
            push({dst + 1, dst + 1, pc + 1, iu[0], iu[2], true});
            pc++;
            continue;
        }
        case 0x2C: {
            const int yes = eval_cond(di.aux);
            if (yes < 0) return false;
            if (yes) {
                pc = dst;
                continue;
            }
            break;
        }
        case 0x2D:
            if (((s.b >> di.aux) & 1) == !(num & 1)) {
                pc = dst;
                continue;
            }
            break;
        default: break;
        }
        pc++;
    }
    return false;
}

} // namespace pica
