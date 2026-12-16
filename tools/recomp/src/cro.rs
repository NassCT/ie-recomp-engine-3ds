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
    let end = at.checked_add(4)?;
    Some(u32::from_le_bytes(b.get(at..end)?.try_into().ok()?))
}

fn cstring(b: &[u8], at: u32) -> String {
    let tail = b.get(at as usize..).unwrap_or_default();
    let end = tail.iter().position(|&c| c == 0).unwrap_or(tail.len());
    String::from_utf8_lossy(&tail[..end]).into_owned()
}

/// entries of the table whose offset and count are header fields `field` and `field + 4`
fn table(b: &[u8], field: u32, entry: u32) -> Option<Vec<u32>> {
    let (at, count) = (word(b, field)?, word(b, field.checked_add(4)?)?);
    if count > 0x100000 {
        return None;
    }
    let mut out = Vec::with_capacity(count as usize);
    for i in 0..count {
        let off = i.checked_mul(entry).and_then(|o| at.checked_add(o))?;
        out.push(off);
    }
    Some(out)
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
            let (at, count) = (
                word(b, e.checked_add(12).ok_or_else(bad)?).ok_or_else(bad)?,
                word(b, e.checked_add(16).ok_or_else(bad)?).ok_or_else(bad)?,
            );
            for i in 0..count.min(0x100000) {
                let off = i.checked_mul(8).and_then(|o| at.checked_add(o)).ok_or_else(bad)?;
                anonymous_imports.push((module.clone(), word(b, off).ok_or_else(bad)?));
            }
        }
        let mut relocations = Vec::new();
        for e in table(b, 0x128, 12).ok_or_else(bad)? {
            let kind_off = (e as usize).checked_add(4).ok_or_else(bad)?;
            let seg_off = (e as usize).checked_add(5).ok_or_else(bad)?;
            let kind = *b.get(kind_off).ok_or_else(bad)?;
            // type 2 (and 10) store an absolute address; the games seen use nothing else
            if matches!(kind, 2 | 10) {
                let segment = *b.get(seg_off).ok_or_else(bad)? as u32;
                let addend_off = e.checked_add(8).ok_or_else(bad)?;
                relocations.push((word(b, e).ok_or_else(bad)?, segment, word(b, addend_off).ok_or_else(bad)?));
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
        let off = tag >> 4;
        (off < s.size.max(1)).then(|| place(s).checked_add(off))?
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
        let at_u = at as usize;
        if let Some(end) = at_u.checked_add(4)
            && let Some(slot) = bytes.get_mut(at_u..end)
        {
            slot.copy_from_slice(&value.to_le_bytes());
        }
    }
    let mut dynamic = BTreeSet::new();
    for &tag in &m.import_slots {
        if let Some(at) = m.resolve(tag, place) {
            let at_u = at as usize;
            if let Some(end) = at_u.checked_add(4)
                && let Some(slot) = bytes.get_mut(at_u..end)
            {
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

#[cfg(test)]
mod tests {
    use super::*;

    fn put(b: &mut [u8], at: usize, v: u32) {
        b[at..at + 4].copy_from_slice(&v.to_le_bytes());
    }

    /// A small module made by hand: code at 0x300, data at 0x340, one export, one import slot
    /// and one internal relocation.
    fn sample() -> Vec<u8> {
        let mut b = vec![0u8; 0x400];
        b[0x80..0x84].copy_from_slice(b"CRO0");
        b[0x3F0] = b'm';
        put(&mut b, 0xC0, 0x3F0);
        // segments: code, rodata, data, bss
        put(&mut b, 0xC8, 0x180);
        put(&mut b, 0xCC, 4);
        for (i, (offset, size, kind)) in [(0x300, 0x40, CODE), (0, 0, RODATA), (0x340, 0x20, DATA), (0, 0x10, BSS)]
            .into_iter()
            .enumerate()
        {
            put(&mut b, 0x180 + i * 12, offset);
            put(&mut b, 0x184 + i * 12, size);
            put(&mut b, 0x188 + i * 12, kind);
        }
        // one named export: code + 0x10
        put(&mut b, 0xD0, 0x1B0);
        put(&mut b, 0xD4, 1);
        put(&mut b, 0x1B4, 0x10 << 4);
        // one import slot: data + 4
        put(&mut b, 0xF8, 0x1C0);
        put(&mut b, 0xFC, 1);
        put(&mut b, 0x1C0, (4 << 4) | 2);
        // one absolute relocation: data + 0 = code + 0x20
        put(&mut b, 0x128, 0x1D0);
        put(&mut b, 0x12C, 1);
        put(&mut b, 0x1D0, 2);
        b[0x1D4] = 2;
        b[0x1D5] = 0;
        put(&mut b, 0x1D8, 0x20);
        b
    }

    #[test]
    fn parses_the_tables() {
        let m = Module::parse(&sample()).unwrap();
        assert_eq!(m.name, "m");
        assert_eq!(m.segments.len(), 4);
        assert_eq!(m.exports, vec![0x10 << 4]);
        assert_eq!(m.import_slots, vec![(4 << 4) | 2]);
        assert_eq!(m.relocations, vec![(2, 0, 0x20)]);
        assert!(m.anonymous_imports.is_empty());
    }

    #[test]
    fn refuses_other_files() {
        assert!(Module::parse(&[0u8; 0x200]).is_err());
        let mut b = sample();
        put(&mut b, 0xC8, 0x3FC); // segment table past the end
        assert!(Module::parse(&b).is_err());
    }

    #[test]
    fn places_segments_as_loaded_at_zero() {
        let b = sample();
        let m = Module::parse(&b).unwrap();
        let place = file_place(b.len());
        assert_eq!(m.code_exports(place), vec![0x310]);
        assert_eq!(m.resolve((4 << 4) | 3, place), Some(0x1004)); // BSS after the file
        assert_eq!(m.resolve(0x40 << 4, place), None); // past the code segment
    }

    #[test]
    fn applies_relocations_and_hides_import_slots() {
        let mut b = sample();
        put(&mut b, 0x344, 0xDEAD_BEEF);
        let m = Module::parse(&b).unwrap();
        let (bytes, dynamic) = image_bytes(&m, &b);
        assert_eq!(word(&bytes, 0x340), Some(0x320));
        assert_eq!(word(&bytes, 0x344), Some(0));
        assert_eq!(dynamic.into_iter().collect::<Vec<_>>(), vec![0x344]);
    }

    #[test]
    fn c_names() {
        assert_eq!(c_name("ina_main3ogre"), "ina_main3ogre");
        assert_eq!(c_name("a-b.c"), "a_b_c");
    }
}
