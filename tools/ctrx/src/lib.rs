//! ctrx: unpacks or inspects a decrypted 3DS dump for analysis.
//!
//! Usage:
//!   ctrx [--code-only] <dump.3ds|dump.cxi|dump.cia> [out_dir]   (out_dir defaults to ./extracted)
//!   ctrx inspect [--json] <dump.3ds|dump.cxi|dump.cia>
//!
//! Unpack writes exheader.bin, exefs/*, code.bin (decompressed .code), romfs/**,
//! and info.txt with the memory layout and anything relevant to recompilation.
//! With --code-only, the RomFS's files aren't written but for the code modules (CRO, CRS, CRR):
//! the recompiler needs only the code.
//!
//! `inspect` reads the dump metadata without writing anything to disk, printing a
//! human-readable summary by default or a JSON object when `--json` is passed.

mod lz;
mod ncch;
mod romfs;
mod util;

use std::fmt::Write as _;
use std::fs;
use std::path::{Path, PathBuf};

const USAGE: &str = "\
usage:
  ctrx [--code-only] <dump.3ds|dump.cxi|dump.cia> [out_dir]
  ctrx inspect [--json] <dump.3ds|dump.cxi|dump.cia>";

#[derive(Debug, Clone, PartialEq, Eq)]
enum Command {
    Unpack {
        input: PathBuf,
        out: PathBuf,
        code_only: bool,
    },
    Inspect {
        input: PathBuf,
        json: bool,
    },
}

fn parse_cli(args: &[String]) -> Result<Command, &'static str> {
    if args.is_empty() {
        return Err(USAGE);
    }
    if args[0] == "inspect" {
        let mut json = false;
        let mut input: Option<&str> = None;
        for arg in &args[1..] {
            if arg == "--json" {
                json = true;
            } else if arg.starts_with('-') {
                return Err(USAGE);
            } else if input.is_none() {
                input = Some(arg.as_str());
            } else {
                return Err(USAGE);
            }
        }
        let input = input.ok_or(USAGE)?;
        return Ok(Command::Inspect {
            input: PathBuf::from(input),
            json,
        });
    }

    let mut code_only = false;
    let mut positional: Vec<&str> = Vec::new();
    for arg in args {
        if arg == "--code-only" {
            code_only = true;
        } else if arg.starts_with('-') {
            return Err(USAGE);
        } else {
            positional.push(arg.as_str());
        }
    }
    if positional.is_empty() || positional.len() > 2 {
        return Err(USAGE);
    }
    Ok(Command::Unpack {
        input: PathBuf::from(positional[0]),
        out: PathBuf::from(positional.get(1).copied().unwrap_or("extracted")),
        code_only,
    })
}

pub fn command_line() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let cmd = match parse_cli(&args) {
        Ok(c) => c,
        Err(usage) => {
            eprintln!("{usage}");
            std::process::exit(2);
        }
    };
    let result = match cmd {
        Command::Unpack { input, out, code_only } => run(&input, &out, code_only),
        Command::Inspect { input, json } => run_inspect(&input, json),
    };
    if let Err(e) = result {
        eprintln!("error: {e}");
        std::process::exit(1);
    }
}

fn is_code_module(path: &Path) -> bool {
    let ext = path.extension().and_then(|e| e.to_str()).unwrap_or("");
    ext.eq_ignore_ascii_case("cro") || ext.eq_ignore_ascii_case("crs") || ext.eq_ignore_ascii_case("crr")
}

fn normalize_rel_path(path: &Path) -> String {
    path.components()
        .map(|c| c.as_os_str().to_string_lossy().into_owned())
        .collect::<Vec<_>>()
        .join("/")
}

#[derive(Debug, Clone, PartialEq, Eq)]
struct InspectInfo {
    title_id: String,
    product_code: String,
    title: String,
    size: u64,
    partition_size: u64,
    code_compressed: bool,
    code_size: Option<u64>,
    romfs_size: u64,
    romfs_files: usize,
    cro_count: usize,
    modules: Vec<String>,
}

impl InspectInfo {
    fn format_text(&self) -> String {
        let mut out = String::new();
        writeln!(out, "title id:     {}", self.title_id).unwrap();
        writeln!(out, "product code: {}", self.product_code).unwrap();
        writeln!(out, "title:        {}", self.title).unwrap();
        writeln!(out, "size:         {} bytes", self.size).unwrap();
        writeln!(out, "partition:    {} bytes", self.partition_size).unwrap();
        writeln!(out, "code compressed: {}", self.code_compressed).unwrap();
        if let Some(sz) = self.code_size {
            writeln!(out, "code size:    {sz} bytes").unwrap();
        }
        writeln!(out, "romfs size:   {} bytes", self.romfs_size).unwrap();
        writeln!(out, "romfs files:  {}", self.romfs_files).unwrap();
        writeln!(out, "cro modules:  {}", self.cro_count).unwrap();
        for m in &self.modules {
            writeln!(out, "  {m}").unwrap();
        }
        out
    }

    fn format_json(&self) -> String {
        let mut out = String::new();
        out.push_str("{\n");
        writeln!(out, "  \"title_id\": \"{}\",", json_escape(&self.title_id)).unwrap();
        writeln!(out, "  \"product_code\": \"{}\",", json_escape(&self.product_code)).unwrap();
        writeln!(out, "  \"title\": \"{}\",", json_escape(&self.title)).unwrap();
        writeln!(out, "  \"size\": {},", self.size).unwrap();
        writeln!(out, "  \"partition_size\": {},", self.partition_size).unwrap();
        writeln!(out, "  \"code_compressed\": {},", self.code_compressed).unwrap();
        match self.code_size {
            Some(sz) => writeln!(out, "  \"code_size\": {sz},").unwrap(),
            None => writeln!(out, "  \"code_size\": null,").unwrap(),
        }
        writeln!(out, "  \"romfs_size\": {},", self.romfs_size).unwrap();
        writeln!(out, "  \"romfs_files\": {},", self.romfs_files).unwrap();
        writeln!(out, "  \"cro_count\": {},", self.cro_count).unwrap();
        out.push_str("  \"modules\": [");
        for (i, m) in self.modules.iter().enumerate() {
            if i > 0 {
                out.push_str(", ");
            }
            write!(out, "\"{}\"", json_escape(m)).unwrap();
        }
        out.push_str("]\n}\n");
        out
    }
}

fn json_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len());
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\x08' => out.push_str("\\b"),
            '\x0C' => out.push_str("\\f"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => {
                write!(out, "\\u{:04x}", c as u32).unwrap();
            }
            c => out.push(c),
        }
    }
    out
}

fn inspect_bytes(file: &[u8]) -> Result<InspectInfo, String> {
    let (start, end) = ncch::main_partition(file)?;
    let n = ncch::Ncch::parse(&file[start..end])?;

    let (title, code_compressed) = match n.exheader {
        Some(raw) => {
            let ex = ncch::ExHeader::parse(raw);
            (ex.title, ex.code_compressed)
        }
        None => (String::new(), false),
    };

    let code_size = match &n.exefs {
        Some(region) => {
            let exefs = &n.data[region.offset..region.offset + region.size];
            ncch::exefs_files(exefs)?
                .into_iter()
                .find(|f| f.name == ".code")
                .map(|f| f.data.len() as u64)
        }
        None => None,
    };

    let (romfs_size, romfs_files, modules) = match &n.romfs {
        Some(r) => {
            let romfs = &n.data[r.offset..r.offset + r.size];
            let files = romfs::list(romfs)?;
            let mut mods = Vec::new();
            for f in &files {
                if is_code_module(&f.path) {
                    mods.push(normalize_rel_path(&f.path));
                }
            }
            (r.size as u64, files.len(), mods)
        }
        None => (0, 0, Vec::new()),
    };

    Ok(InspectInfo {
        title_id: format!("{:016X}", n.program_id),
        product_code: n.product_code,
        title,
        size: file.len() as u64,
        partition_size: (end - start) as u64,
        code_compressed,
        code_size,
        romfs_size,
        romfs_files,
        cro_count: modules.len(),
        modules,
    })
}

fn run_inspect(input: &Path, json: bool) -> Result<(), String> {
    let handle = fs::File::open(input).map_err(|e| format!("{}: {e}", input.display()))?;
    // SAFETY: the dump is only read, and isn't expected to change while we run
    let file = unsafe { memmap2::Mmap::map(&handle) }.map_err(|e| format!("{}: {e}", input.display()))?;
    let info = inspect_bytes(&file)?;
    if json {
        print!("{}", info.format_json());
    } else {
        print!("{}", info.format_text());
    }
    Ok(())
}

fn write(path: &Path, data: &[u8]) -> Result<(), String> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("{}: {e}", parent.display()))?;
    }
    fs::write(path, data).map_err(|e| format!("{}: {e}", path.display()))
}

fn run(input: &Path, out: &Path, code_only: bool) -> Result<(), String> {
    // mapped, not read: untrimmed dumps are 4 GiB and we only touch partition 0
    let handle = fs::File::open(input).map_err(|e| format!("{}: {e}", input.display()))?;
    // SAFETY: the dump is only read, and isn't expected to change while we run
    let file = unsafe { memmap2::Mmap::map(&handle) }.map_err(|e| format!("{}: {e}", input.display()))?;
    // Keep the command-line contract: --code-only omits RomFS assets but
    // has historically written all of ExeFS. The phone needs no ExeFS copy.
    let info = unpack_bytes_with(&file, out, code_only, true, &mut || Ok(()))?;
    print!("{info}");
    Ok(())
}

/// The exact executable partition identity. A caller can reject an unsupported
/// cartridge before touching its code or hashing its entire contents.
pub fn cartridge_identity(file: &[u8]) -> Result<(u64, String), String> {
    let (start, end) = ncch::main_partition(file)?;
    let n = ncch::Ncch::parse(&file[start..end])?;
    Ok((n.program_id, n.product_code))
}

/// Extracts code from an already mapped, caller-owned cartridge. No process is
/// started and no ROM image is copied. The progress function is invoked between
/// files and can stop the operation; a caller should use a private staging dir.
pub fn unpack_bytes(file: &[u8], out: &Path, code_only: bool, progress: &mut dyn FnMut() -> Result<(), String>) -> Result<String, String> {
    unpack_bytes_with(file, out, code_only, !code_only, progress)
}

fn unpack_bytes_with(file: &[u8], out: &Path, code_only: bool, copy_exefs: bool, progress: &mut dyn FnMut() -> Result<(), String>) -> Result<String, String> {
    progress()?;
    let (start, end) = ncch::main_partition(file)?;
    let n = ncch::Ncch::parse(&file[start..end])?;

    let mut info = String::new();
    writeln!(info, "program id:   {:016X}", n.program_id).unwrap();
    writeln!(info, "product code: {}", n.product_code).unwrap();

    let exheader = n.exheader.ok_or("NCCH has no exheader (not an executable partition)")?;
    write(&out.join("exheader.bin"), exheader)?;
    let ex = ncch::ExHeader::parse(exheader);
    writeln!(info, "title:        {}", ex.title).unwrap();
    writeln!(info, "\n[memory layout]").unwrap();
    for (name, seg) in [(".text", &ex.text), (".rodata", &ex.rodata), (".data", &ex.data)] {
        writeln!(
            info,
            "{name:<8} addr {:08X}  size {:08X}  pages {}",
            seg.address, seg.size, seg.pages
        )
        .unwrap();
    }
    writeln!(info, ".bss     size {:08X}", ex.bss_size).unwrap();
    writeln!(info, "stack    size {:08X}", ex.stack_size).unwrap();
    writeln!(info, "code compressed: {}", ex.code_compressed).unwrap();
    writeln!(info, "\n[system module dependencies]").unwrap();
    for id in &ex.dependencies {
        writeln!(info, "{id:016X}").unwrap();
    }

    let exefs_region = n.exefs.as_ref().ok_or("NCCH has no ExeFS")?;
    let exefs = &n.data[exefs_region.offset..exefs_region.offset + exefs_region.size];
    writeln!(info, "\n[exefs]").unwrap();
    for f in ncch::exefs_files(exefs)? {
        writeln!(info, "{:<8} {:08X} bytes", f.name, f.data.len()).unwrap();
        progress()?;
        if copy_exefs {
            write(&out.join("exefs").join(&f.name), f.data)?;
        }
        if f.name == ".code" {
            let code = if ex.code_compressed {
                lz::decompress(f.data)?
            } else {
                f.data.to_vec()
            };
            let expected = (ex.text.pages + ex.rodata.pages + ex.data.pages) as usize * 0x1000;
            writeln!(
                info,
                "code.bin {:08X} bytes (segments span {:08X})",
                code.len(),
                expected
            )
            .unwrap();
            write(&out.join("code.bin"), &code)?;
        }
    }

    if let Some(r) = &n.romfs {
        let romfs = &n.data[r.offset..r.offset + r.size];
        let files = romfs::list(romfs)?;
        let mut modules = Vec::new();
        for f in &files {
            progress()?;
            // code modules are code: the recompiler reads them even when the rest of the RomFS stays packed
            let module = is_code_module(&f.path);
            if !code_only || module {
                write(&out.join("romfs").join(&f.path), &romfs[f.offset..f.offset + f.size])?;
            }
            if module {
                modules.push(f.path.display().to_string());
            }
        }
        writeln!(info, "\n[romfs]\n{} files", files.len()).unwrap();
        writeln!(info, "\n[dynamic code modules (CRO/CRS/CRR)]").unwrap();
        if modules.is_empty() {
            writeln!(info, "none").unwrap();
        }
        for m in modules {
            writeln!(info, "{m}").unwrap();
        }
    }

    write(&out.join("info.txt"), info.as_bytes())?;
    progress()?;
    Ok(info)
}

#[cfg(test)]
mod tests {
    use super::*;

    const NONE: u32 = 0xFFFF_FFFF;

    fn utf16le(s: &str) -> Vec<u8> {
        s.encode_utf16().flat_map(|u| u.to_le_bytes()).collect()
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

    fn build_synthetic_ncch_with_romfs() -> Vec<u8> {
        // Build a minimal IVFC RomFS containing 3 files, 2 of which are CRO/CRS modules.
        let mut dm = Vec::new();
        let mut fm = Vec::new();
        let f_cro = push_file(&mut fm, 0x18, NONE, 0, 4, "ina_main3ogre.cro");
        let f_crs = push_file(&mut fm, 0x18, f_cro, 4, 3, "STATIC.CRS");
        let f_dat = push_file(&mut fm, 0, NONE, 7, 2, "data.bin");
        let _root = push_dir(&mut dm, 0, NONE, 0x18, f_dat, "");
        let sub = push_dir(&mut dm, 0, NONE, NONE, f_crs, "dll");
        assert_eq!(sub, 0x18);

        let payload = b"CRO0CRSXY";
        let l3_off = 0x1000usize;
        let dir_off = 0x40usize;
        let file_off = (dir_off + dm.len() + 3) & !3;
        let data_off = (file_off + fm.len() + 15) & !15;
        let mut romfs = vec![0u8; (l3_off + data_off + payload.len() + 0x1FF) & !0x1FF];
        romfs[0..4].copy_from_slice(b"IVFC");
        romfs[0x08..0x0C].copy_from_slice(&0x20u32.to_le_bytes());
        romfs[0x4C..0x50].copy_from_slice(&12u32.to_le_bytes()); // block_shift = 12 (0x1000)
        romfs[l3_off + 0x0C..l3_off + 0x10].copy_from_slice(&(dir_off as u32).to_le_bytes());
        romfs[l3_off + 0x10..l3_off + 0x14].copy_from_slice(&(dm.len() as u32).to_le_bytes());
        romfs[l3_off + 0x1C..l3_off + 0x20].copy_from_slice(&(file_off as u32).to_le_bytes());
        romfs[l3_off + 0x20..l3_off + 0x24].copy_from_slice(&(fm.len() as u32).to_le_bytes());
        romfs[l3_off + 0x24..l3_off + 0x28].copy_from_slice(&(data_off as u32).to_le_bytes());
        romfs[l3_off + dir_off..l3_off + dir_off + dm.len()].copy_from_slice(&dm);
        romfs[l3_off + file_off..l3_off + file_off + fm.len()].copy_from_slice(&fm);
        romfs[l3_off + data_off..l3_off + data_off + payload.len()].copy_from_slice(payload);

        // ExeFS (0x400 bytes) with a 16-byte .code entry at offset 0x600.
        let exefs_off = 0x600usize;
        let exefs_size = 0x400usize;
        let romfs_off = exefs_off + exefs_size;
        let mut ncch = vec![0u8; romfs_off + romfs.len()];
        ncch[0x100..0x104].copy_from_slice(b"NCCH");
        ncch[0x118..0x120].copy_from_slice(&0x0004_0000_000F_4800u64.to_le_bytes());
        ncch[0x150..0x15A].copy_from_slice(b"CTR-P-AXGP");
        ncch[0x180..0x184].copy_from_slice(&0x400u32.to_le_bytes());
        ncch[0x18D] = 0x2; // Executable
        ncch[0x18F] = 0x4; // NoCrypto
        ncch[0x1A0..0x1A4].copy_from_slice(&((exefs_off / 0x200) as u32).to_le_bytes());
        ncch[0x1A4..0x1A8].copy_from_slice(&((exefs_size / 0x200) as u32).to_le_bytes());
        ncch[0x1B0..0x1B4].copy_from_slice(&((romfs_off / 0x200) as u32).to_le_bytes());
        ncch[0x1B4..0x1B8].copy_from_slice(&((romfs.len() / 0x200) as u32).to_le_bytes());
        // ExHeader
        ncch[0x200..0x206].copy_from_slice(b"IE3EUR");
        ncch[0x20D] = 1; // code_compressed
        // ExeFS header + .code
        ncch[exefs_off..exefs_off + 5].copy_from_slice(b".code");
        ncch[exefs_off + 8..exefs_off + 12].copy_from_slice(&0u32.to_le_bytes());
        ncch[exefs_off + 12..exefs_off + 16].copy_from_slice(&16u32.to_le_bytes());
        ncch[romfs_off..romfs_off + romfs.len()].copy_from_slice(&romfs);
        ncch
    }

    #[test]
    fn parse_cli_handles_unpack_and_inspect_modes() {
        let s = |xs: &[&str]| xs.iter().map(|v| (*v).to_string()).collect::<Vec<_>>();
        assert_eq!(
            parse_cli(&s(&["game.3ds"])),
            Ok(Command::Unpack {
                input: PathBuf::from("game.3ds"),
                out: PathBuf::from("extracted"),
                code_only: false,
            })
        );
        assert_eq!(
            parse_cli(&s(&["--code-only", "game.3ds", "out"])),
            Ok(Command::Unpack {
                input: PathBuf::from("game.3ds"),
                out: PathBuf::from("out"),
                code_only: true,
            })
        );
        assert_eq!(
            parse_cli(&s(&["inspect", "game.3ds"])),
            Ok(Command::Inspect {
                input: PathBuf::from("game.3ds"),
                json: false,
            })
        );
        assert_eq!(
            parse_cli(&s(&["inspect", "--json", "game.3ds"])),
            Ok(Command::Inspect {
                input: PathBuf::from("game.3ds"),
                json: true,
            })
        );
        assert_eq!(
            parse_cli(&s(&["inspect", "game.3ds", "--json"])),
            Ok(Command::Inspect {
                input: PathBuf::from("game.3ds"),
                json: true,
            })
        );
        assert!(parse_cli(&s(&[])).is_err());
        assert!(parse_cli(&s(&["inspect"])).is_err());
        assert!(parse_cli(&s(&["inspect", "--unknown", "game.3ds"])).is_err());
        assert!(parse_cli(&s(&["inspect", "a.3ds", "b.3ds"])).is_err());
    }

    #[test]
    fn inspect_bytes_reports_metadata_text_and_json() {
        let ncch = build_synthetic_ncch_with_romfs();
        let info = inspect_bytes(&ncch).expect("valid synthetic NCCH");
        assert_eq!(info.title_id, "00040000000F4800");
        assert_eq!(info.product_code, "CTR-P-AXGP");
        assert_eq!(info.title, "IE3EUR");
        assert_eq!(info.size, ncch.len() as u64);
        assert_eq!(info.partition_size, ncch.len() as u64);
        assert!(info.code_compressed);
        assert_eq!(info.code_size, Some(16));
        assert_eq!(info.romfs_files, 3);
        assert_eq!(info.cro_count, 2);
        assert_eq!(info.modules, vec!["dll/STATIC.CRS", "dll/ina_main3ogre.cro"]);

        let text = info.format_text();
        assert!(text.contains("title id:     00040000000F4800\n"));
        assert!(text.contains("product code: CTR-P-AXGP\n"));
        assert!(text.contains("title:        IE3EUR\n"));
        assert!(text.contains("cro modules:  2\n"));

        let json = info.format_json();
        assert!(json.starts_with("{\n"));
        assert!(json.ends_with("}\n"));
        assert!(json.contains("\"title_id\": \"00040000000F4800\","));
        assert!(json.contains("\"product_code\": \"CTR-P-AXGP\","));
        assert!(json.contains("\"title\": \"IE3EUR\","));
        assert!(json.contains(&format!("\"size\": {},", ncch.len())));
        assert!(json.contains("\"code_compressed\": true,"));
        assert!(json.contains("\"code_size\": 16,"));
        assert!(json.contains("\"romfs_files\": 3,"));
        assert!(json.contains("\"cro_count\": 2,"));
        assert!(json.contains("\"modules\": [\"dll/STATIC.CRS\", \"dll/ina_main3ogre.cro\"]"));
    }

    #[test]
    fn desktop_code_only_keeps_exefs_but_phone_omits_it() {
        let mut ncch = build_synthetic_ncch_with_romfs();
        ncch[0x20D] = 0; // the fixture's sixteen code bytes are uncompressed
        let root = std::env::temp_dir().join(format!("ctrx-exefs-contract-{}", std::process::id()));
        fs::create_dir(&root).expect("new test directory");
        let image = root.join("synthetic.cxi");
        fs::write(&image, &ncch).unwrap();
        let desktop = root.join("desktop");
        run(&image, &desktop, true).unwrap();
        let phone = root.join("phone");
        unpack_bytes(&ncch, &phone, true, &mut || Ok(())).unwrap();
        assert_eq!(fs::read(desktop.join("code.bin")).unwrap(), fs::read(phone.join("code.bin")).unwrap());
        assert!(desktop.join("exefs/.code").is_file());
        assert!(!phone.join("exefs").exists());
        assert!(desktop.join("romfs/dll/STATIC.CRS").is_file());
        assert!(phone.join("romfs/dll/STATIC.CRS").is_file());
        assert!(!desktop.join("romfs/data.bin").exists());
        assert!(!phone.join("romfs/data.bin").exists());
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn json_serialization_escapes_special_and_control_characters() {
        let info = InspectInfo {
            title_id: "00040000000F4800".into(),
            product_code: "CTR\"P\\X".into(),
            title: "Line1\nLine2\t\x01\r".into(),
            size: 4096,
            partition_size: 2048,
            code_compressed: false,
            code_size: None,
            romfs_size: 0,
            romfs_files: 0,
            cro_count: 1,
            modules: vec!["sub/\"bad\"\\mod.cro".into()],
        };
        let json = info.format_json();
        assert!(json.contains("\"product_code\": \"CTR\\\"P\\\\X\","));
        assert!(json.contains("\"title\": \"Line1\\nLine2\\t\\u0001\\r\","));
        assert!(json.contains("\"code_size\": null,"));
        assert!(json.contains("\"modules\": [\"sub/\\\"bad\\\"\\\\mod.cro\"]"));
        assert!(!json.contains('\x01'));
    }
}
