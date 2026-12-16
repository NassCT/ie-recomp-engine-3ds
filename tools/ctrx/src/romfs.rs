//! RomFS (IVFC level 3) directory walk and extraction.

use crate::util::{u32_at, u64_at};
use std::collections::HashSet;
use std::path::{Path, PathBuf};

const NONE: u32 = 0xFFFF_FFFF;

pub struct RomFile {
    pub path: PathBuf,
    pub offset: usize,
    pub size: usize,
}

struct Level3<'a> {
    base: &'a [u8],
    dir_meta: &'a [u8],
    file_meta: &'a [u8],
    file_data: usize,
}

/// Lists every file in the RomFS with its byte range inside `romfs`.
pub fn list(romfs: &[u8]) -> Result<Vec<RomFile>, String> {
    if romfs.len() < 0x60 || &romfs[0..4] != b"IVFC" {
        return Err("RomFS missing IVFC magic".into());
    }
    let master_hash_size = u32_at(romfs, 0x08) as usize;
    let block_shift = u32_at(romfs, 0x4C);
    if block_shift >= 31 {
        return Err(format!("RomFS IVFC block shift out of range ({block_shift})"));
    }
    let block_size = 1usize
        .checked_shl(block_shift)
        .ok_or("RomFS IVFC block size overflow")?;
    let l3_off = 0x60usize
        .checked_add(master_hash_size)
        .and_then(|v| v.checked_next_multiple_of(block_size))
        .ok_or("RomFS level 3 offset overflow")?;
    let base = romfs.get(l3_off..).ok_or("RomFS level 3 offset out of range")?;
    if base.len() < 0x28 {
        return Err("RomFS level 3 header truncated".into());
    }

    let slice = |at: usize| -> Result<&[u8], String> {
        let off = u32_at(base, at) as usize;
        let len = u32_at(base, at + 4) as usize;
        let end = off.checked_add(len).ok_or("RomFS level 3 table overflow")?;
        base.get(off..end)
            .ok_or_else(|| "RomFS level 3 table out of range".to_string())
    };
    let l3 = Level3 {
        base,
        dir_meta: slice(0x0C)?,
        file_meta: slice(0x1C)?,
        file_data: u32_at(base, 0x24) as usize,
    };

    let mut out = Vec::new();
    let mut visited_dirs = HashSet::new();
    let mut visited_files = HashSet::new();
    walk_dir(&l3, 0, Path::new(""), &mut out, 0, &mut visited_dirs, &mut visited_files)?;
    for f in &mut out {
        f.offset = f
            .offset
            .checked_add(l3_off)
            .ok_or("RomFS file offset overflow")?;
    }
    Ok(out)
}

fn name_at(meta: &[u8], at: usize, len: usize) -> Result<String, String> {
    let end = at.checked_add(len).ok_or("RomFS name offset overflow")?;
    let raw = meta.get(at..end).ok_or("RomFS name out of range")?;
    let units: Vec<u16> = raw.as_chunks::<2>().0.iter().map(|&c| u16::from_le_bytes(c)).collect();
    let name = String::from_utf16_lossy(&units);
    // names become output paths, so refuse anything that could escape the output dir
    if name.is_empty() || name == "." || name == ".." || name.contains(['/', '\\', '\0', ':']) {
        return Err(format!("RomFS entry has an unsafe name: {name:?}"));
    }
    Ok(name)
}

fn walk_dir(
    l3: &Level3,
    dir: u32,
    path: &Path,
    out: &mut Vec<RomFile>,
    depth: u32,
    visited_dirs: &mut HashSet<u32>,
    visited_files: &mut HashSet<u32>,
) -> Result<(), String> {
    if depth > 64 {
        return Err("RomFS directory tree too deep (corrupt?)".into());
    }
    if !visited_dirs.insert(dir) {
        return Err("RomFS directory cycle detected".into());
    }
    let d = dir as usize;
    if d.checked_add(0x18).is_none_or(|e| e > l3.dir_meta.len()) {
        return Err("RomFS directory entry out of range".into());
    }

    let mut file = u32_at(l3.dir_meta, d + 0x0C);
    while file != NONE {
        if !visited_files.insert(file) {
            return Err("RomFS file list cycle detected".into());
        }
        let f = file as usize;
        if f.checked_add(0x20).is_none_or(|e| e > l3.file_meta.len()) {
            return Err("RomFS file entry out of range".into());
        }
        let data_off = usize::try_from(u64_at(l3.file_meta, f + 0x08)).map_err(|_| "RomFS file offset overflow")?;
        let size = usize::try_from(u64_at(l3.file_meta, f + 0x10)).map_err(|_| "RomFS file size overflow")?;
        let name_len = u32_at(l3.file_meta, f + 0x1C) as usize;
        let name = name_at(l3.file_meta, f + 0x20, name_len)?;
        let offset = l3
            .file_data
            .checked_add(data_off)
            .ok_or("RomFS file offset overflow")?;
        let end = offset.checked_add(size).ok_or("RomFS file range overflow")?;
        if end > l3.base.len() {
            return Err(format!("RomFS file {name} extends past the RomFS"));
        }
        out.push(RomFile {
            path: path.join(name),
            offset,
            size,
        });
        file = u32_at(l3.file_meta, f + 0x04);
    }

    let mut child = u32_at(l3.dir_meta, d + 0x08);
    while child != NONE {
        let c = child as usize;
        if c.checked_add(0x18).is_none_or(|e| e > l3.dir_meta.len()) {
            return Err("RomFS directory entry out of range".into());
        }
        let name_len = u32_at(l3.dir_meta, c + 0x14) as usize;
        let name = name_at(l3.dir_meta, c + 0x18, name_len)?;
        walk_dir(l3, child, &path.join(name), out, depth + 1, visited_dirs, visited_files)?;
        child = u32_at(l3.dir_meta, c + 0x04);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn utf16le(s: &str) -> Vec<u8> {
        s.encode_utf16().flat_map(|u| u.to_le_bytes()).collect()
    }

    fn build_romfs(dir_meta: &[u8], file_meta: &[u8], data: &[u8]) -> Vec<u8> {
        let block_shift = 12u32; // 0x1000
        let l3_off = 0x1000usize;
        let dir_off = 0x40usize;
        let file_off = (dir_off + dir_meta.len() + 3) & !3;
        let data_off = (file_off + file_meta.len() + 15) & !15;
        let mut buf = vec![0u8; l3_off + data_off + data.len()];
        buf[0..4].copy_from_slice(b"IVFC");
        buf[0x08..0x0C].copy_from_slice(&0x20u32.to_le_bytes()); // master_hash_size
        buf[0x4C..0x50].copy_from_slice(&block_shift.to_le_bytes());
        // Level 3 header at l3_off
        buf[l3_off + 0x0C..l3_off + 0x10].copy_from_slice(&(dir_off as u32).to_le_bytes());
        buf[l3_off + 0x10..l3_off + 0x14].copy_from_slice(&(dir_meta.len() as u32).to_le_bytes());
        buf[l3_off + 0x1C..l3_off + 0x20].copy_from_slice(&(file_off as u32).to_le_bytes());
        buf[l3_off + 0x20..l3_off + 0x24].copy_from_slice(&(file_meta.len() as u32).to_le_bytes());
        buf[l3_off + 0x24..l3_off + 0x28].copy_from_slice(&(data_off as u32).to_le_bytes());
        buf[l3_off + dir_off..l3_off + dir_off + dir_meta.len()].copy_from_slice(dir_meta);
        buf[l3_off + file_off..l3_off + file_off + file_meta.len()].copy_from_slice(file_meta);
        buf[l3_off + data_off..l3_off + data_off + data.len()].copy_from_slice(data);
        buf
    }

    fn push_dir(meta: &mut Vec<u8>, parent: u32, sibling: u32, child: u32, file: u32, name: &str) -> u32 {
        let off = meta.len() as u32;
        let nb = utf16le(name);
        meta.extend_from_slice(&parent.to_le_bytes());
        meta.extend_from_slice(&sibling.to_le_bytes());
        meta.extend_from_slice(&child.to_le_bytes());
        meta.extend_from_slice(&file.to_le_bytes());
        meta.extend_from_slice(&NONE.to_le_bytes());
        meta.extend_from_slice(&(nb.len() as u32).to_le_bytes());
        meta.extend_from_slice(&nb);
        while (meta.len() & 3) != 0 {
            meta.push(0);
        }
        off
    }

    fn push_file(meta: &mut Vec<u8>, parent: u32, sibling: u32, data_off: u64, size: u64, name: &str) -> u32 {
        let off = meta.len() as u32;
        let nb = utf16le(name);
        meta.extend_from_slice(&parent.to_le_bytes());
        meta.extend_from_slice(&sibling.to_le_bytes());
        meta.extend_from_slice(&data_off.to_le_bytes());
        meta.extend_from_slice(&size.to_le_bytes());
        meta.extend_from_slice(&NONE.to_le_bytes());
        meta.extend_from_slice(&(nb.len() as u32).to_le_bytes());
        meta.extend_from_slice(&nb);
        while (meta.len() & 3) != 0 {
            meta.push(0);
        }
        off
    }

    #[test]
    fn lists_nested_romfs_files_with_exact_offsets() {
        let mut dm = Vec::new();
        let mut fm = Vec::new();
        let f_root = push_file(&mut fm, 0, NONE, 0, 5, "a.bin");
        let f_sub = push_file(&mut fm, 0x18, NONE, 5, 4, "b.cro");
        let _root = push_dir(&mut dm, 0, NONE, 0x18, f_root, "");
        let sub_off = push_dir(&mut dm, 0, NONE, NONE, f_sub, "sub");
        assert_eq!(sub_off, 0x18);

        let payload = b"HELLO1234";
        let romfs = build_romfs(&dm, &fm, payload);
        let files = list(&romfs).expect("valid romfs");
        assert_eq!(files.len(), 2);
        assert_eq!(files[0].path, PathBuf::from("a.bin"));
        assert_eq!(&romfs[files[0].offset..files[0].offset + files[0].size], b"HELLO");
        assert_eq!(files[1].path, PathBuf::from("sub").join("b.cro"));
        assert_eq!(&romfs[files[1].offset..files[1].offset + files[1].size], b"1234");
    }

    #[test]
    fn rejects_invalid_ivfc_block_shift_and_magic() {
        assert!(list(&[0u8; 0x20]).is_err());
        let mut ivfc = vec![0u8; 0x100];
        ivfc[0..4].copy_from_slice(b"IVFC");
        ivfc[0x4C..0x50].copy_from_slice(&40u32.to_le_bytes());
        assert!(list(&ivfc).is_err());
    }

    #[test]
    fn rejects_directory_and_file_cycles() {
        // Directory cycle: root -> child (0x18) -> child (0x18)
        let mut dm = Vec::new();
        let _root = push_dir(&mut dm, 0, NONE, 0x18, NONE, "");
        let child = push_dir(&mut dm, 0, NONE, 0x18, NONE, "loop");
        assert_eq!(child, 0x18);
        let romfs = build_romfs(&dm, &[], &[]);
        assert!(list(&romfs).is_err());

        // File linked-list cycle: file 0 -> sibling 0
        let mut dm2 = Vec::new();
        let mut fm2 = Vec::new();
        let f0 = push_file(&mut fm2, 0, 0, 0, 1, "x");
        let _root2 = push_dir(&mut dm2, 0, NONE, NONE, f0, "");
        let romfs2 = build_romfs(&dm2, &fm2, b"Z");
        assert!(list(&romfs2).is_err());
    }

    #[test]
    fn rejects_traversal_names_and_oob_file_ranges() {
        for bad in ["..", ".", "a/b", "a\\b", "C:x", "bad\0name"] {
            let mut dm = Vec::new();
            let mut fm = Vec::new();
            let f = push_file(&mut fm, 0, NONE, 0, 1, bad);
            let _root = push_dir(&mut dm, 0, NONE, NONE, f, "");
            let romfs = build_romfs(&dm, &fm, b"X");
            assert!(list(&romfs).is_err(), "expected rejection for {bad:?}");
        }

        // File size extends past RomFS end
        let mut dm = Vec::new();
        let mut fm = Vec::new();
        let f = push_file(&mut fm, 0, NONE, 0, 1024, "big.bin");
        let _root = push_dir(&mut dm, 0, NONE, NONE, f, "");
        let romfs = build_romfs(&dm, &fm, b"tiny");
        assert!(list(&romfs).is_err());

        // File offset overflow
        let mut dm2 = Vec::new();
        let mut fm2 = Vec::new();
        let f2 = push_file(&mut fm2, 0, NONE, u64::MAX - 2, 16, "ovf.bin");
        let _root2 = push_dir(&mut dm2, 0, NONE, NONE, f2, "");
        let romfs2 = build_romfs(&dm2, &fm2, b"tiny");
        assert!(list(&romfs2).is_err());
    }
}
