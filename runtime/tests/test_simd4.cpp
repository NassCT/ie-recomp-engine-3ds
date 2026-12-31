// The processor's vectors (SSE2, NEON) and the plain loops of video/simd4.h give the same bits, operation by operation.
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#define SIMD4_OPS ops_here
#include "simd4_ops.inc"

#include <cstdio>
#include <map>

void ops_plain(std::vector<std::pair<std::string, std::vector<uint32_t>>> &out);

int main() {
    std::vector<std::pair<std::string, std::vector<uint32_t>>> here, plain;
    ops_here(here);
    ops_plain(plain);
    if (here.size() != plain.size()) return std::printf("FAIL: not the same operations\n"), 1;
    std::map<std::string, size_t> wrong;
    for (size_t i = 0; i < here.size(); i++)
        if (here[i] != plain[i]) wrong[plain[i].first]++;
    for (const auto &[name, count] : wrong) std::printf("FAIL: %s differs, %zu times\n", name.c_str(), count);
    if (!wrong.empty()) return 1;
    std::printf("ok: %s, %zu results\n", PICA_SSE2 ? "SSE2" : PICA_NEON ? "NEON" : "plain loops", here.size());
    return 0;
}
