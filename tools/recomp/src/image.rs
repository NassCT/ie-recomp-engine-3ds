//! The game executable as laid out in memory, built from ctrx's `code.bin` + `exheader.bin`.

use crate::cro;
use std::collections::BTreeSet;
use std::path::Path;

pub struct Segment {
    pub addr: u32,
    pub size: u32,
}

pub struct Image {
    /// Base address of `bytes` (the start of .text; 0 for a CRO module).
    pub base: u32,
    /// Where execution starts (none for a CRO module, entered only through its exports).
    pub entry: Option<u32>,
    /// Likely entry points known from outside the code (a module's exports), bit 0 set for Thumb.
    pub seeds: Vec<u32>,
    /// Words the module loader fills in with other modules' addresses: unknown until run time.
    pub dynamic: BTreeSet<u32>,
    /// .text, .rodata and .data back to back, each padded to whole pages.
    pub bytes: Vec<u8>,
    pub text: Segment,
    pub rodata: Segment,
    pub data: Segment,
}

fn u32_at(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes(b[at..at + 4].try_into().unwrap())
}

impl Image {
    /// Loads from a ctrx output directory.
    pub fn load(extracted: &Path) -> Result<Image, String> {
        let read = |name: &str| {
            let p = extracted.join(name);
            std::fs::read(&p).map_err(|e| format!("{}: {e} (run ctrx first)", p.display()))
        };
        let exheader = read("exheader.bin")?;
        if exheader.len() < 0x40 {
            return Err("exheader.bin is too small (expected at least 0x40 bytes)".into());
        }
        let bytes = read("code.bin")?;
        let seg = |at| Segment {
            addr: u32_at(&exheader, at),
            size: u32_at(&exheader, at + 8),
        };
        let mut image = Image {
            base: u32_at(&exheader, 0x10),
            entry: Some(u32_at(&exheader, 0x10)),
            seeds: Vec::new(),
            dynamic: BTreeSet::new(),
            text: seg(0x10),
            rodata: seg(0x20),
            data: seg(0x30),
            bytes,
        };
        for (name, s) in [(".text", &image.text), (".rodata", &image.rodata), (".data", &image.data)] {
            if s.size == 0 {
                continue;
            }
            let end = s
                .addr
                .checked_add(s.size)
                .ok_or_else(|| format!("exheader {name} segment overflows 32-bit address space"))?;
            let start_off = s
                .addr
                .checked_sub(image.base)
                .ok_or_else(|| format!("exheader {name} segment precedes .text base"))?;
            let end_off = end
                .checked_sub(image.base)
                .ok_or_else(|| format!("exheader {name} segment precedes .text base"))?;
            if start_off as usize > image.bytes.len() || end_off as usize > image.bytes.len() {
                return Err("code.bin is smaller than the exheader's segments".into());
            }
        }
        // a game with CRO modules describes its own code in static.crs: what the modules take from
        // it (exports, found only through the modules) and where the loader writes theirs
        let modules = module_files(extracted);
        if let Some(crs) = modules.iter().find(|p| {
            p.extension()
                .and_then(|e| e.to_str())
                .is_some_and(|e| e.eq_ignore_ascii_case("crs"))
        }) {
            let file = std::fs::read(crs).map_err(|e| format!("{}: {e}", crs.display()))?;
            let m = cro::Module::parse(&file).map_err(|e| format!("{}: {e}", crs.display()))?;
            let absolute = |s: &cro::Segment| s.offset;
            image.seeds = m.code_exports(absolute);
            image.dynamic = m.import_slots.iter().filter_map(|&t| m.resolve(t, absolute)).collect();
            // what the modules import from it without a name
            for other in modules.iter().filter(|p| {
                p.extension()
                    .and_then(|e| e.to_str())
                    .is_some_and(|e| e.eq_ignore_ascii_case("cro"))
            }) {
                let file = std::fs::read(other).map_err(|e| format!("{}: {e}", other.display()))?;
                let o = cro::Module::parse(&file).map_err(|e| format!("{}: {e}", other.display()))?;
                for (from, tag) in &o.anonymous_imports {
                    if *from == m.name && m.segments.get((tag & 0xF) as usize).is_some_and(|s| s.kind == cro::CODE) {
                        image.seeds.extend(m.resolve(*tag, absolute));
                    }
                }
            }
        }
        Ok(image)
    }

    /// A CRO module's file, as if loaded at address 0. `imported` are its code addresses other
    /// modules take without a name.
    pub fn module(file: &[u8], imported: &[u32]) -> Result<(Image, cro::Module), String> {
        let m = cro::Module::parse(file)?;
        let code = m.code().ok_or("the module has no code")?;
        for s in &m.segments {
            if s.kind == cro::BSS || s.size == 0 {
                continue;
            }
            let end = s
                .offset
                .checked_add(s.size)
                .ok_or("a CRO segment overflows 32-bit address space")?;
            if end as usize > file.len() {
                return Err("a CRO segment runs past the end of the file".into());
            }
        }
        let segment = |kind: u32| {
            m.segments
                .iter()
                .find(|s| s.kind == kind && s.size > 0)
                .map_or(Segment { addr: 0, size: 0 }, |s| Segment { addr: s.offset, size: s.size })
        };
        let (bytes, dynamic) = cro::image_bytes(&m, file);
        let mut seeds = m.code_exports(cro::file_place(file.len()));
        seeds.extend_from_slice(imported);
        let image = Image {
            base: 0,
            entry: None,
            seeds,
            dynamic,
            bytes,
            text: Segment { addr: code.offset, size: code.size },
            rodata: segment(cro::RODATA),
            data: segment(cro::DATA),
        };
        Ok((image, m))
    }

    /// A word discovery may take as known: not one the module loader fills in.
    pub fn value(&self, addr: u32) -> Option<u32> {
        if self.dynamic.contains(&addr) {
            return None;
        }
        self.u32(addr)
    }

    pub fn in_text(&self, addr: u32) -> bool {
        addr.checked_sub(self.text.addr).is_some_and(|off| off < self.text.size)
    }

    pub fn u32(&self, addr: u32) -> Option<u32> {
        let off = addr.checked_sub(self.base)? as usize;
        let end = off.checked_add(4)?;
        self.bytes
            .get(off..end)
            .map(|b| u32::from_le_bytes(b.try_into().unwrap()))
    }

    pub fn u16(&self, addr: u32) -> Option<u16> {
        let off = addr.checked_sub(self.base)? as usize;
        let end = off.checked_add(2)?;
        self.bytes
            .get(off..end)
            .map(|b| u16::from_le_bytes(b.try_into().unwrap()))
    }
}

/// The extracted CRO, CRS files (ctrx writes them under romfs/), sorted by path.
pub fn module_files(extracted: &Path) -> Vec<std::path::PathBuf> {
    fn walk(dir: &Path, out: &mut Vec<std::path::PathBuf>) {
        let Ok(entries) = std::fs::read_dir(dir) else { return };
        for e in entries.flatten() {
            let p = e.path();
            if p.is_dir() {
                walk(&p, out);
            } else if p
                .extension()
                .and_then(|x| x.to_str())
                .is_some_and(|x| x.eq_ignore_ascii_case("cro") || x.eq_ignore_ascii_case("crs"))
            {
                out.push(p);
            }
        }
    }
    let mut out = Vec::new();
    walk(&extracted.join("romfs"), &mut out);
    out.sort();
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn image_accessors_respect_bounds_and_dynamic_words() {
        let mut dynamic = BTreeSet::new();
        dynamic.insert(0x0010_0004);
        let img = Image {
            base: 0x0010_0000,
            entry: Some(0x0010_0000),
            seeds: Vec::new(),
            dynamic,
            bytes: vec![0x78, 0x56, 0x34, 0x12, 0xEF, 0xBE, 0xAD, 0xDE],
            text: Segment { addr: 0x0010_0000, size: 8 },
            rodata: Segment { addr: 0, size: 0 },
            data: Segment { addr: 0, size: 0 },
        };
        assert!(img.in_text(0x0010_0000));
        assert!(!img.in_text(0x0010_0008));
        assert_eq!(img.u32(0x0010_0000), Some(0x1234_5678));
        assert_eq!(img.u16(0x0010_0002), Some(0x1234));
        assert_eq!(img.value(0x0010_0000), Some(0x1234_5678));
        assert_eq!(img.value(0x0010_0004), None); // dynamic slot hidden from constant folding
        assert_eq!(img.u32(0x000F_FFFC), None); // below base
        assert_eq!(img.u32(0x0010_0006), None); // past end
    }

    #[test]
    fn load_rejects_short_exheader_and_oob_segments() {
        let dir = std::env::temp_dir().join(format!("recomp_img_test_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();

        // Exheader shorter than 0x40 bytes
        std::fs::write(dir.join("exheader.bin"), [0u8; 0x20]).unwrap();
        std::fs::write(dir.join("code.bin"), [0u8; 0x100]).unwrap();
        assert!(Image::load(&dir).is_err());

        // Segment overflows 32-bit address space
        let mut exh = vec![0u8; 0x40];
        exh[0x10..0x14].copy_from_slice(&0xFFFF_F000u32.to_le_bytes());
        exh[0x18..0x1C].copy_from_slice(&0x2000u32.to_le_bytes());
        std::fs::write(dir.join("exheader.bin"), &exh).unwrap();
        assert!(Image::load(&dir).is_err());

        // Segment larger than code.bin
        let mut exh2 = vec![0u8; 0x40];
        exh2[0x10..0x14].copy_from_slice(&0x0010_0000u32.to_le_bytes());
        exh2[0x18..0x1C].copy_from_slice(&0x1000u32.to_le_bytes());
        std::fs::write(dir.join("exheader.bin"), &exh2).unwrap();
        assert!(Image::load(&dir).is_err());

        // Valid minimal image loads cleanly
        std::fs::write(dir.join("code.bin"), vec![0u8; 0x1000]).unwrap();
        let loaded = Image::load(&dir).expect("valid image");
        assert_eq!(loaded.base, 0x0010_0000);
        assert_eq!(loaded.text.size, 0x1000);

        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn in_text_and_accessors_do_not_overflow_near_u32_max() {
        let img = Image {
            base: 0,
            entry: None,
            seeds: Vec::new(),
            dynamic: BTreeSet::new(),
            bytes: vec![0u8; 8],
            text: Segment { addr: 0xFFFF_FFF0, size: 0x20 },
            rodata: Segment { addr: 0, size: 0 },
            data: Segment { addr: 0, size: 0 },
        };
        assert!(img.in_text(0xFFFF_FFF0));
        assert!(img.in_text(0xFFFF_FFFF));
        assert!(!img.in_text(0x0000_0000));
        assert_eq!(img.u32(0xFFFF_FFFE), None);
        assert_eq!(img.u16(0xFFFF_FFFF), None);
    }

    #[test]
    fn module_rejects_oob_code_segment() {
        let mut b = vec![0u8; 0x200];
        b[0x80..0x84].copy_from_slice(b"CRO0");
        let put = |buf: &mut [u8], at: usize, v: u32| buf[at..at + 4].copy_from_slice(&v.to_le_bytes());
        put(&mut b, 0xC0, 0x1F0);
        put(&mut b, 0xC8, 0x180);
        put(&mut b, 0xCC, 1);
        put(&mut b, 0x180, 0x1E0); // offset
        put(&mut b, 0x184, 0x100); // size runs past 0x200
        put(&mut b, 0x188, cro::CODE);
        assert!(Image::module(&b, &[]).is_err());
    }
}
