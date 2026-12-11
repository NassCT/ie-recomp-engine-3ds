//! CRO and CRS modules (the 3DS's dynamic code modules), read from their files for recompiling.
//!
//! Copyright (c) 2026 NassCT. The layout of a module follows Zakuro (fearkov, MIT): see
//! THIRD_PARTY.md.
//!
//! A CRO is position-independent: every address it stores is a "segment tag" (segment index in
//! the low 4 bits, offset in the rest) that the loader turns into an address. The recompiler
//! works on the file as if it were loaded at address 0, so its code addresses are file offsets
//! and the generated C adds the address it was loaded at.

use std::collections::BTreeSet;

pub const CODE: u32 = 0;
pub const RODATA: u32 = 1;
pub const DATA: u32 = 2;
pub const BSS: u32 = 3;

#[derive(Clone, Copy, Debug)]
pub struct Segment {
    pub offset: u32,
    pub size: u32,
    pub kind: u32,
}

pub struct Module {
    pub name: String,
    pub segments: Vec<Segment>,
    /// exported symbols, as segment tags (named and indexed)
    pub exports: Vec<u32>,
    /// segment tags of the words the loader fills with imported addresses
    pub import_slots: Vec<u32>,
    /// what this module takes from others without a name: (module name, segment tag there)
    pub anonymous_imports: Vec<(String, u32)>,
    /// (target tag, symbol segment, addend) for each relocation inside the module
    pub relocations: Vec<(u32, u32, u32)>,
}

fn word(b: &[u8], at: u32) -> Option<u32> {
    let at = at as usize;
    Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?))
}

fn cstring(b: &[u8], at: u32) -> String {
    let tail = b.get(at as usize..).unwrap_or_default();
    let end = tail.iter().position(|&c| c == 0).unwrap_or(tail.len());
    String::from_utf8_lossy(&tail[..end]).into_owned()
}

/// entries of the table whose offset and count are header fields `field` and `field + 4`
fn table(b: &[u8], field: u32, entry: u32) -> Option<Vec<u32>> {
    let (at, count) = (word(b, field)?, word(b, field + 4)?);
    if count > 0x100000 {
        return None;
    }
    Some((0..count).map(|i| at + i * entry).collect())
}

impl Module {
    pub fn parse(b: &[u8]) -> Result<Module, String> {
        if b.get(0x80..0x84) != Some(b"CRO0") {
            return Err("not a CRO or CRS module".into());
        }
        let bad = || "a CRO table runs past the end of the file".to_string();
        let segments = table(b, 0xC8, 12)
            .ok_or_else(bad)?
            .into_iter()
            .map(|e| Some(Segment { offset: word(b, e)?, size: word(b, e + 4)?, kind: word(b, e + 8)? }))
            .collect::<Option<Vec<_>>>()
            .ok_or_else(bad)?;
        let mut exports = Vec::new();
        for e in table(b, 0xD0, 8).ok_or_else(bad)? {
            exports.push(word(b, e + 4).ok_or_else(bad)?);
        }
        for e in table(b, 0xD8, 4).ok_or_else(bad)? {
            exports.push(word(b, e).ok_or_else(bad)?);
        }
        let mut import_slots = Vec::new();
        for e in table(b, 0xF8, 12).ok_or_else(bad)? {
            import_slots.push(word(b, e).ok_or_else(bad)?);
        }
        let mut anonymous_imports = Vec::new();
        for e in table(b, 0xF0, 20).ok_or_else(bad)? {
            let module = cstring(b, word(b, e).ok_or_else(bad)?);
            let (at, count) = (word(b, e + 12).ok_or_else(bad)?, word(b, e + 16).ok_or_else(bad)?);
            for i in 0..count.min(0x100000) {
                anonymous_imports.push((module.clone(), word(b, at + i * 8).ok_or_else(bad)?));
            }
        }
        let mut relocations = Vec::new();
        for e in table(b, 0x128, 12).ok_or_else(bad)? {
            let kind = *b.get(e as usize + 4).ok_or_else(bad)?;
            // type 2 (and 10) store an absolute address; the games seen use nothing else
            if matches!(kind, 2 | 10) {
                let segment = *b.get(e as usize + 5).ok_or_else(bad)? as u32;
                relocations.push((word(b, e).ok_or_else(bad)?, segment, word(b, e + 8).ok_or_else(bad)?));
            }
        }
        Ok(Module {
            name: cstring(b, word(b, 0xC0).ok_or_else(bad)?),
            segments,
            exports,
            import_slots,
            anonymous_imports,
            relocations,
        })
    }

    /// where the segment tag points, given where each segment is
    pub fn resolve(&self, tag: u32, place: impl Fn(&Segment) -> u32) -> Option<u32> {
        let s = self.segments.get((tag & 0xF) as usize)?;
        (tag >> 4 < s.size.max(1)).then(|| place(s) + (tag >> 4))
    }

    /// the code segment
    pub fn code(&self) -> Option<Segment> {
        self.segments.iter().copied().find(|s| s.kind == CODE && s.size > 0)
    }

    fn kind_of(&self, tag: u32) -> Option<u32> {
        self.segments.get((tag & 0xF) as usize).map(|s| s.kind)
    }

    /// code addresses of the exports, given where each segment is
    pub fn code_exports(&self, place: impl Fn(&Segment) -> u32 + Copy) -> Vec<u32> {
        self.exports
            .iter()
            .filter(|&&t| self.kind_of(t) == Some(CODE))
            .filter_map(|&t| self.resolve(t, place))
            .collect()
    }
}

/// where a module's segments are when it's read as loaded at 0: its file offsets, and BSS (which
/// isn't in the file) after the file, so its addresses can't be taken for code
pub fn file_place(file_len: usize) -> impl Fn(&Segment) -> u32 + Copy {
    let bss = (file_len as u32).next_multiple_of(0x1000);
    move |s: &Segment| if s.kind == BSS { bss } else { s.offset }
}

/// A module's file as if loaded at 0: its internal relocations applied (so pointers to its code
/// in its data lead discovery to functions), import slots left as unknown.
pub fn image_bytes(m: &Module, file: &[u8]) -> (Vec<u8>, BTreeSet<u32>) {
    let place = file_place(file.len());
    let mut bytes = file.to_vec();
    for &(target, segment, addend) in &m.relocations {
        let Some(at) = m.resolve(target, place) else { continue };
        let Some(s) = m.segments.get(segment as usize) else { continue };
        let value = place(s).wrapping_add(addend);
        if let Some(slot) = bytes.get_mut(at as usize..at as usize + 4) {
            slot.copy_from_slice(&value.to_le_bytes());
        }
    }
    let mut dynamic = BTreeSet::new();
    for &tag in &m.import_slots {
        if let Some(at) = m.resolve(tag, place) {
            if let Some(slot) = bytes.get_mut(at as usize..at as usize + 4) {
                slot.copy_from_slice(&0u32.to_le_bytes());
            }
            dynamic.insert(at);
        }
    }
    (bytes, dynamic)
}

/// A C identifier for a module name.
pub fn c_name(name: &str) -> String {
    name.chars().map(|c| if c.is_ascii_alphanumeric() { c } else { '_' }).collect()
}
