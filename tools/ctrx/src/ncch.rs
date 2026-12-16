//! NCSD (cartridge image) and NCCH (content partition) parsing.

use crate::util::{u32_at, u64_at};

pub const MEDIA_UNIT: u64 = 0x200;

/// Byte range of partition 0 (the game's executable content) inside a
/// `.3ds`/`.cci`, the whole file for a bare `.cxi`, or a decrypted `.cia`'s
/// first content (an update's, as GodMode9's "Decrypt file" writes it).
pub fn main_partition(data: &[u8]) -> Result<(usize, usize), String> {
    if data.len() >= 0x200 && &data[0x100..0x104] == b"NCSD" {
        let offset = (u32_at(data, 0x120) as u64)
            .checked_mul(MEDIA_UNIT)
            .ok_or("NCSD partition 0 offset overflow")?;
        let size = (u32_at(data, 0x124) as u64)
            .checked_mul(MEDIA_UNIT)
            .ok_or("NCSD partition 0 size overflow")?;
        let end = offset.checked_add(size).ok_or("NCSD partition 0 range overflow")?;
        if end > data.len() as u64 {
            return Err("NCSD partition 0 extends past end of file (truncated dump?)".into());
        }
        Ok((offset as usize, end as usize))
    } else if data.len() >= 0x200 && &data[0x100..0x104] == b"NCCH" {
        Ok((0, data.len()))
    } else if data.len() >= 0x20 && u32_at(data, 0) == 0x2020 {
        cia_content(data)
    } else {
        Err("not an NCSD (.3ds/.cci) or NCCH (.cxi) image".into())
    }
}

/// A CIA's first content: header, certificates, ticket and TMD come first, each
/// 64-byte aligned. Its TMD record says whether the content is still encrypted
fn cia_content(data: &[u8]) -> Result<(usize, usize), String> {
    let align = |x: u64| x.checked_add(63).map(|v| v & !63);
    let certs = align(0x2020).ok_or("CIA header overflow")?;
    let ticket = certs
        .checked_add(align(u32_at(data, 8) as u64).ok_or("CIA certs size overflow")?)
        .ok_or("CIA offset overflow")?;
    let tmd = ticket
        .checked_add(align(u32_at(data, 12) as u64).ok_or("CIA ticket size overflow")?)
        .ok_or("CIA offset overflow")?;
    let contents = tmd
        .checked_add(align(u32_at(data, 16) as u64).ok_or("CIA TMD size overflow")?)
        .ok_or("CIA offset overflow")?;
    let be32 = |at: usize| -> Result<u32, String> {
        let end = at.checked_add(4).ok_or("CIA offset overflow")?;
        data.get(at..end)
            .map(|b| u32::from_be_bytes([b[0], b[1], b[2], b[3]]))
            .ok_or_else(|| "CIA is truncated".to_string())
    };
    let tmd_u = usize::try_from(tmd).map_err(|_| "CIA TMD offset overflow")?;
    let sig = match be32(tmd_u)? {
        0x10003 => 0x23Cusize,
        0x10004 => 0x13Cusize,
        0x10005 => 0x7Cusize,
        t => return Err(format!("CIA: unknown TMD signature type {t:#x}")),
    };
    let record = tmd_u
        .checked_add(4 + sig + 0xC4 + 64 * 0x24)
        .ok_or("CIA record offset overflow")?;
    let flags = be32(record.checked_add(4).ok_or("CIA record offset overflow")?)?;
    if flags & 1 != 0 {
        return Err("this .cia is encrypted; decrypt it with GodMode9 (Decrypt file) first".into());
    }
    let hi = be32(record.checked_add(8).ok_or("CIA record offset overflow")?)? as u64;
    let lo = be32(record.checked_add(12).ok_or("CIA record offset overflow")?)? as u64;
    let size = (hi << 32) | lo;
    let end = contents.checked_add(size).ok_or("CIA content range overflow")?;
    if end > data.len() as u64 {
        return Err("CIA content extends past end of file (truncated?)".into());
    }
    Ok((contents as usize, end as usize))
}

pub struct Region {
    pub offset: usize,
    pub size: usize,
}

pub struct Ncch<'a> {
    pub data: &'a [u8],
    pub program_id: u64,
    pub product_code: String,
    pub exheader: Option<&'a [u8]>,
    pub exefs: Option<Region>,
    pub romfs: Option<Region>,
}

impl<'a> Ncch<'a> {
    pub fn parse(data: &'a [u8]) -> Result<Self, String> {
        if data.len() < 0x200 || &data[0x100..0x104] != b"NCCH" {
            return Err("missing NCCH magic".into());
        }
        // flags[7] bit 2: NoCrypto. Anything else needs keys we don't handle.
        let flags7 = data[0x18F];
        if flags7 & 0x4 == 0 {
            return Err("NCCH is encrypted; decrypt it with GodMode9 (\"Decrypt file\") first".into());
        }

        let program_id = u64_at(data, 0x118);
        let product_code = String::from_utf8_lossy(&data[0x150..0x160])
            .trim_end_matches('\0')
            .to_string();

        let exheader_size = u32_at(data, 0x180) as usize;
        let exheader = if exheader_size >= 0x400 {
            if data.len() < 0x600 {
                return Err("NCCH truncated inside exheader".into());
            }
            Some(&data[0x200..0x600])
        } else {
            None
        };

        let region = |off_at: usize, label: &str| -> Result<Option<Region>, String> {
            let offset = (u32_at(data, off_at) as u64)
                .checked_mul(MEDIA_UNIT)
                .ok_or_else(|| format!("NCCH {label} offset overflow"))?;
            let size = (u32_at(data, off_at + 4) as u64)
                .checked_mul(MEDIA_UNIT)
                .ok_or_else(|| format!("NCCH {label} size overflow"))?;
            if size == 0 {
                return Ok(None);
            }
            let end = offset
                .checked_add(size)
                .ok_or_else(|| format!("NCCH {label} range overflow"))?;
            if end > data.len() as u64 {
                return Err(format!("NCCH {label} extends past end of partition (truncated dump?)"));
            }
            Ok(Some(Region {
                offset: offset as usize,
                size: size as usize,
            }))
        };

        Ok(Ncch {
            data,
            program_id,
            product_code,
            exheader,
            exefs: region(0x1A0, "ExeFS")?,
            romfs: region(0x1B0, "RomFS")?,
        })
    }
}

pub struct CodeSegment {
    pub address: u32,
    pub pages: u32,
    pub size: u32,
}

pub struct ExHeader {
    pub title: String,
    pub code_compressed: bool,
    pub text: CodeSegment,
    pub rodata: CodeSegment,
    pub data: CodeSegment,
    pub stack_size: u32,
    pub bss_size: u32,
    pub dependencies: Vec<u64>,
}

impl ExHeader {
    pub fn parse(raw: &[u8]) -> Self {
        let seg = |at: usize| CodeSegment {
            address: u32_at(raw, at),
            pages: u32_at(raw, at + 4),
            size: u32_at(raw, at + 8),
        };
        let dependencies = (0..48)
            .map(|i| u64_at(raw, 0x40 + i * 8))
            .filter(|&id| id != 0)
            .collect();
        ExHeader {
            title: String::from_utf8_lossy(&raw[0..8]).trim_end_matches('\0').to_string(),
            code_compressed: raw[0xD] & 1 != 0,
            text: seg(0x10),
            stack_size: u32_at(raw, 0x1C),
            rodata: seg(0x20),
            data: seg(0x30),
            bss_size: u32_at(raw, 0x3C),
            dependencies,
        }
    }
}

pub struct ExefsFile<'a> {
    pub name: String,
    pub data: &'a [u8],
}

pub fn exefs_files(exefs: &[u8]) -> Result<Vec<ExefsFile<'_>>, String> {
    if exefs.len() < 0x200 {
        return Err("ExeFS shorter than its header".into());
    }
    let mut files = Vec::new();
    for i in 0..10 {
        let entry = &exefs[i * 16..i * 16 + 16];
        if entry[0] == 0 {
            continue;
        }
        let name = String::from_utf8_lossy(&entry[..8]).trim_end_matches('\0').to_string();
        if name.is_empty() || name == "." || name == ".." || name.contains(['/', '\\', '\0', ':']) {
            return Err(format!("ExeFS entry has an unsafe name: {name:?}"));
        }
        let offset = 0x200usize
            .checked_add(u32_at(entry, 8) as usize)
            .ok_or_else(|| format!("ExeFS file {name} offset overflow"))?;
        let size = u32_at(entry, 12) as usize;
        let end = offset
            .checked_add(size)
            .ok_or_else(|| format!("ExeFS file {name} range overflow"))?;
        if end > exefs.len() {
            return Err(format!("ExeFS file {name} extends past the ExeFS"));
        }
        files.push(ExefsFile {
            name,
            data: &exefs[offset..end],
        });
    }
    Ok(files)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn valid_ncch_stub() -> Vec<u8> {
        let mut buf = vec![0u8; 0x1000];
        buf[0x100..0x104].copy_from_slice(b"NCCH");
        buf[0x118..0x120].copy_from_slice(&0x0004_0000_000F_4800u64.to_le_bytes());
        buf[0x150..0x15A].copy_from_slice(b"CTR-P-AXGP");
        buf[0x180..0x184].copy_from_slice(&0x400u32.to_le_bytes()); // exheader size
        buf[0x18F] = 0x4; // NoCrypto
        // ExHeader at 0x200..0x600
        buf[0x200..0x206].copy_from_slice(b"IE3EUR");
        buf[0x20D] = 1; // code_compressed
        buf[0x210..0x214].copy_from_slice(&0x0010_0000u32.to_le_bytes()); // text addr
        buf[0x214..0x218].copy_from_slice(&1u32.to_le_bytes()); // text pages
        buf[0x218..0x21C].copy_from_slice(&0x1000u32.to_le_bytes()); // text size
        buf[0x21C..0x220].copy_from_slice(&0x4000u32.to_le_bytes()); // stack size
        buf[0x23C..0x240].copy_from_slice(&0x2000u32.to_le_bytes()); // bss size
        buf[0x240..0x248].copy_from_slice(&0x0004_0130_0000_1202u64.to_le_bytes()); // dependency 0
        // ExeFS at offset 3*0x200 = 0x600, size 2*0x200 = 0x400
        buf[0x1A0..0x1A4].copy_from_slice(&3u32.to_le_bytes());
        buf[0x1A4..0x1A8].copy_from_slice(&2u32.to_le_bytes());
        // RomFS at offset 5*0x200 = 0xA00, size 3*0x200 = 0x600
        buf[0x1B0..0x1B4].copy_from_slice(&5u32.to_le_bytes());
        buf[0x1B4..0x1B8].copy_from_slice(&3u32.to_le_bytes());
        buf
    }

    #[test]
    fn parses_valid_ncch_and_exheader() {
        let buf = valid_ncch_stub();
        let ncch = Ncch::parse(&buf).expect("valid NCCH should parse");
        assert_eq!(ncch.program_id, 0x0004_0000_000F_4800);
        assert_eq!(ncch.product_code, "CTR-P-AXGP");
        assert_eq!(ncch.exefs.as_ref().map(|r| (r.offset, r.size)), Some((0x600, 0x400)));
        assert_eq!(ncch.romfs.as_ref().map(|r| (r.offset, r.size)), Some((0xA00, 0x600)));

        let exh = ExHeader::parse(ncch.exheader.expect("exheader present"));
        assert_eq!(exh.title, "IE3EUR");
        assert!(exh.code_compressed);
        assert_eq!(exh.text.address, 0x0010_0000);
        assert_eq!(exh.text.size, 0x1000);
        assert_eq!(exh.stack_size, 0x4000);
        assert_eq!(exh.bss_size, 0x2000);
        assert_eq!(exh.dependencies, vec![0x0004_0130_0000_1202]);
    }

    #[test]
    fn rejects_encrypted_short_and_bad_magic_ncch() {
        assert!(Ncch::parse(&[0u8; 0x100]).is_err());
        let mut buf = valid_ncch_stub();
        buf[0x18F] = 0; // encrypted (NoCrypto clear)
        assert!(Ncch::parse(&buf).is_err());
        buf[0x18F] = 0x4;
        buf[0x100..0x104].copy_from_slice(b"NOPE");
        assert!(Ncch::parse(&buf).is_err());
    }

    #[test]
    fn rejects_truncated_exheader_and_regions() {
        let mut buf = vec![0u8; 0x300];
        buf[0x100..0x104].copy_from_slice(b"NCCH");
        buf[0x18F] = 0x4; // NoCrypto
        buf[0x180..0x184].copy_from_slice(&0x400u32.to_le_bytes());
        assert!(Ncch::parse(&buf).is_err());

        // Truncated RomFS must error instead of silently returning None
        let mut buf2 = vec![0u8; 0x600];
        buf2[0x100..0x104].copy_from_slice(b"NCCH");
        buf2[0x18F] = 0x4;
        buf2[0x1B0..0x1B4].copy_from_slice(&3u32.to_le_bytes());
        buf2[0x1B4..0x1B8].copy_from_slice(&10u32.to_le_bytes());
        assert!(Ncch::parse(&buf2).is_err());

        // Overflowing ExeFS offset + size must error
        let mut buf3 = vec![0u8; 0x600];
        buf3[0x100..0x104].copy_from_slice(b"NCCH");
        buf3[0x18F] = 0x4;
        buf3[0x1A0..0x1A4].copy_from_slice(&0xFFFF_FFFFu32.to_le_bytes());
        buf3[0x1A4..0x1A8].copy_from_slice(&1u32.to_le_bytes());
        assert!(Ncch::parse(&buf3).is_err());
    }

    #[test]
    fn main_partition_handles_ncsd_ncch_and_malformed_inputs() {
        // Bare NCCH
        let ncch = valid_ncch_stub();
        assert_eq!(main_partition(&ncch).unwrap(), (0, ncch.len()));

        // Valid NCSD with partition 0 at media unit 2 (0x400), size 4 units (0x800)
        let mut ncsd = vec![0u8; 0xC00];
        ncsd[0x100..0x104].copy_from_slice(b"NCSD");
        ncsd[0x120..0x124].copy_from_slice(&2u32.to_le_bytes());
        ncsd[0x124..0x128].copy_from_slice(&4u32.to_le_bytes());
        assert_eq!(main_partition(&ncsd).unwrap(), (0x400, 0xC00));

        // Truncated NCSD partition 0
        ncsd[0x124..0x128].copy_from_slice(&20u32.to_le_bytes());
        assert!(main_partition(&ncsd).is_err());

        // Truncated CIA header
        let mut cia = vec![0u8; 0x100];
        cia[0..4].copy_from_slice(&0x2020u32.to_le_bytes());
        assert!(main_partition(&cia).is_err());

        // Unknown magic
        assert!(main_partition(&[0u8; 0x200]).is_err());
    }

    #[test]
    fn exefs_extracts_valid_files_and_rejects_unsafe_or_oob() {
        assert!(exefs_files(&[0u8; 0x100]).is_err());

        // Valid two-file ExeFS
        let mut ok = vec![0u8; 0x400];
        ok[0..5].copy_from_slice(b".code");
        ok[8..12].copy_from_slice(&0u32.to_le_bytes());
        ok[12..16].copy_from_slice(&4u32.to_le_bytes());
        ok[0x200..0x204].copy_from_slice(b"CODE");
        ok[16..20].copy_from_slice(b"icon");
        ok[24..28].copy_from_slice(&0x10u32.to_le_bytes());
        ok[28..32].copy_from_slice(&3u32.to_le_bytes());
        ok[0x210..0x213].copy_from_slice(b"ICO");
        let files = exefs_files(&ok).expect("valid exefs");
        assert_eq!(files.len(), 2);
        assert_eq!(files[0].name, ".code");
        assert_eq!(files[0].data, b"CODE");
        assert_eq!(files[1].name, "icon");
        assert_eq!(files[1].data, b"ICO");

        // Rejects traversal, backslash, drive colon, and out-of-bounds size
        for bad in [&b"../bad"[..], &b"a\\b"[..], &b"C:foo"[..], &b".."[..], &b"."[..]] {
            let mut exefs = vec![0u8; 0x400];
            exefs[..bad.len()].copy_from_slice(bad);
            exefs[12..16].copy_from_slice(&4u32.to_le_bytes());
            assert!(exefs_files(&exefs).is_err(), "expected rejection for {:?}", bad);
        }

        let mut oob = vec![0u8; 0x400];
        oob[0..5].copy_from_slice(b".code");
        oob[8..12].copy_from_slice(&0x100u32.to_le_bytes());
        oob[12..16].copy_from_slice(&0x200u32.to_le_bytes()); // past 0x400
        assert!(exefs_files(&oob).is_err());
    }
}
