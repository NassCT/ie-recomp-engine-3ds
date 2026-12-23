// What Inazuma Eleven 3 keeps in its save, by name. layout/ie3.tsv says it; tools/ie3_layout.py turns
// it into layout_tables.h; save_file.h turns a save into the project's own format and back with it.
// The same design as the game layer of IE Recomp's DS engine (runtime/game).
//
// Copyright (c) 2026 NassCT
// SPDX-License-Identifier: MIT
#pragma once

#include <cstddef>
#include <cstdint>

namespace game {

enum class Type : uint8_t {
    U8, U16, U32, I8, I16, I32,
    Flags,  // a bit field, `count` bits
    Text,   // `count` bytes, NUL-terminated, the game's letters
    Counts, // a u8 per index
    Words,  // a u32 per index
    Record, // `count` structures of the same record
};

struct Record;

struct Field {
    const char *path; // "profile.prestige"; inside a record, its own name
    uint32_t at;      // offset in the save (in the record for a record's field)
    Type type;
    uint32_t count;
    const Record *record; // for Type::Record
};

struct Record {
    const char *name;
    uint32_t size;
    const Field *fields;
    size_t field_count;
};

// a part of the save
struct Block {
    const char *name;
    uint32_t at;
    uint32_t size;
};

} // namespace game
