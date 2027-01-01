#![cfg(any(target_os = "android", target_os = "linux"))]
//! The phone's 3DS preparation pipeline. The Android process owns the cartridge
//! FD and the pinned kit. No subprocess, network access, or full cartridge copy.
//! Clang and LLD are the existing DS compiler library's in-process C API.

use sha2::{Digest, Sha256};
use std::ffi::{CStr, CString, c_char, c_int, c_void};
use std::fs::{self, File, OpenOptions};
use std::io::{self, Read, Write};
use std::os::fd::{AsRawFd, FromRawFd, RawFd};
use std::os::unix::fs::FileExt;
use std::path::{Path, PathBuf};

mod kept;
mod pending_ready;

const MIB: u64 = 1024 * 1024;
const WORK_ROOM: u64 = 512 * MIB;
const MAX_CARTRIDGE: u64 = 8 * 1024 * MIB;
const LIBRARY: &str = "libie3_eur.so";
const FORMAT: &str = "ie3-phone-2";
const COMPILE_ROOM: u64 = 64 * MIB;

pub const DONE: c_int = 0;
pub const FAILED: c_int = 1;
pub const STOPPED: c_int = 2;
pub const UNKNOWN_CARTRIDGE: c_int = 3;
pub const NO_ROOM: c_int = 4;
pub const LOCAL_FILE_REQUIRED: c_int = 6;

pub const STEP_READ: c_int = 0;
pub const STEP_TRANSLATE: c_int = 1;
pub const STEP_COMPILE: c_int = 2;
pub const STEP_LINK: c_int = 3;
pub const STEP_FINISH: c_int = 4;

#[derive(Debug)]
enum Error {
    Failed(String),
    Stopped,
    Unknown,
    NoRoom(u64),
    LocalFileRequired,
}

type Result<T> = std::result::Result<T, Error>;
type Progress<'a> = dyn FnMut(c_int, u32) -> bool + 'a;

/// Actual compile-stage inventory, not elapsed time or whole-game progress.
/// Reused is an object whose bytes and inputs were both verified (see kept.rs).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
struct CompileMeasurement {
    completed: u64,
    total: u64,
    reused: u64,
    source_bytes_done: u64,
    source_bytes_total: u64,
    /// 2 when everything is compiled again, the objects kept from before not fitting together.
    attempt: u8,
}
impl CompileMeasurement {
    fn new(total: u64, source_bytes_total: u64) -> Self {
        Self { attempt: 1, completed: 0, total, reused: 0, source_bytes_done: 0, source_bytes_total }
    }
    fn complete(&mut self, source_bytes: u64, reused: bool) -> Result<()> {
        if self.completed >= self.total || self.source_bytes_done > self.source_bytes_total
            || source_bytes > self.source_bytes_total - self.source_bytes_done {
            return Err(Error::Failed("generated source inventory mismatch".into()));
        }
        self.completed += 1;
        self.source_bytes_done += source_bytes;
        self.reused += u64::from(reused);
        Ok(())
    }
    fn legacy_progress(self) -> u32 {
        // Use the unit denominator if all generated source files are empty.
        let (done, total) = if self.source_bytes_total == 0 { (self.completed, self.total) }
            else { (self.source_bytes_done, self.source_bytes_total) };
        (u128::from(done) * 1000 / u128::from(total.max(1))) as u32
    }
}
type CompileProgress<'a> = dyn FnMut(CompileMeasurement) -> bool + 'a;
fn tell_compile(progress: &mut Progress<'_>, measured: &mut CompileProgress<'_>, value: CompileMeasurement) -> Result<()> {
    tell(progress, STEP_COMPILE, value.legacy_progress())?;
    if measured(value) { Ok(()) } else { Err(Error::Stopped) }
}


impl From<io::Error> for Error {
    fn from(e: io::Error) -> Self { Error::Failed(e.to_string()) }
}
impl From<String> for Error {
    fn from(e: String) -> Self { if e == "preparation stopped" { Error::Stopped } else { Error::Failed(e) } }
}
impl From<serde_json::Error> for Error {
    fn from(e: serde_json::Error) -> Self { Error::Failed(e.to_string()) }
}

fn tell(progress: &mut Progress<'_>, step: c_int, done: u32) -> Result<()> {
    if progress(step, done.min(1000)) { Ok(()) } else { Err(Error::Stopped) }
}

fn checkpoint(progress: &mut Progress<'_>, step: c_int, done: u32) -> std::result::Result<(), String> {
    if progress(step, done.min(1000)) { Ok(()) } else { Err("preparation stopped".into()) }
}

fn hex(bytes: impl AsRef<[u8]>) -> String {
    bytes.as_ref().iter().map(|b| format!("{b:02x}")).collect()
}
fn is_sha(value: &str) -> bool {
    value.len() == 64 && value.bytes().all(|b| b.is_ascii_hexdigit())
}

#[derive(Clone, Debug, PartialEq, Eq)]
struct Edition { title_id: u64, product: String, code: String, id: String }

/// The same six European cartridges as the Android module loader. Match both
/// fields, never a filename or an unchecked product code in an arbitrary NCCH.
fn edition(title_id: u64, product: &str) -> Option<Edition> {
    let (code, id) = match title_id {
        0x00040000000F7F00 => ("AXGP", "ie3ogre"),
        0x00040000000F8000 => ("AXGZ", "ie3ogre-esit"),
        0x00040000000F7B00 => ("AXBP", "ie3bomb"),
        0x00040000000F7C00 => ("AXBZ", "ie3bomb-esit"),
        0x00040000000F7D00 => ("AXSP", "ie3spark"),
        0x00040000000F7E00 => ("AXSZ", "ie3spark-esit"),
        _ => return None,
    };
    if product != format!("CTR-P-{code}") { return None; }
    Some(Edition { title_id, product: product.into(), code: code.into(), id: id.into() })
}

/// Duplicate an already open descriptor; its caller retains ownership. Pipes
/// are refused instead of being copied to private storage without permission.
fn cartridge(fd: RawFd) -> Result<(File, u64)> {
    if fd < 0 { return Err(Error::LocalFileRequired); }
    // Duplicate atomically; an invalid/closed descriptor fails rather than
    // constructing a borrowed Rust descriptor with an invalid lifetime.
    let dup = unsafe { libc::fcntl(fd, libc::F_DUPFD_CLOEXEC, 0) };
    if dup < 0 { return Err(Error::LocalFileRequired); }
    let file = unsafe { File::from_raw_fd(dup) };
    // fstat suffices for regular local files. Some providers report length only
    // through seek; preserve their original offset (read_at below ignores it).
    let info = file.metadata().map_err(|_| Error::LocalFileRequired)?;
    let size = if info.is_file() && info.len() > 0 {
        info.len()
    } else {
        let old = unsafe { libc::lseek(file.as_raw_fd(), 0, libc::SEEK_CUR) };
        if old < 0 { return Err(Error::LocalFileRequired); }
        let end = unsafe { libc::lseek(file.as_raw_fd(), 0, libc::SEEK_END) };
        let restore = unsafe { libc::lseek(file.as_raw_fd(), old, libc::SEEK_SET) };
        if end <= 0 || restore < 0 { return Err(Error::LocalFileRequired); }
        end as u64
    };
    if size > MAX_CARTRIDGE { return Err(Error::Unknown); }
    Ok((file, size))
}

fn map_cartridge(file: &File, size: u64) -> Result<memmap2::Mmap> {
    let len = usize::try_from(size).map_err(|_| Error::LocalFileRequired)?;
    // SAFETY: the selected local cartridge remains open/read-only for the
    // preparation. We verify its entire contents before and after generation.
    // Providers unable to supply a mapping require a local file instead.
    unsafe { memmap2::MmapOptions::new().len(len).map(file) }.map_err(|_| Error::LocalFileRequired)
}

fn identify(file: &File, size: u64) -> Result<Edition> {
    let map = map_cartridge(file, size)?;
    let (id, product) = ctrx::cartridge_identity(&map).map_err(|_| Error::Unknown)?;
    edition(id, &product).ok_or(Error::Unknown)
}

/// Digest the raw image in fixed-size buffers, never allocate its whole size.
fn hash_cartridge(file: &File, size: u64, progress: &mut Progress<'_>, step: c_int, begin: u32, span: u32) -> Result<String> {
    let mut buffer = vec![0u8; MIB as usize];
    let mut hash = Sha256::new();
    let mut at = 0u64;
    while at < size {
        tell(progress, step, begin + (at * span as u64 / size) as u32)?;
        let count = (size - at).min(buffer.len() as u64) as usize;
        let mut got = 0;
        while got < count {
            match file.read_at(&mut buffer[got..count], at + got as u64) {
                Ok(0) => return Err(Error::Failed("cartridge changed during preparation".into())),
                Ok(n) => got += n,
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e.into()),
            }
        }
        hash.update(&buffer[..count]);
        at += count as u64;
    }
    let mut extra = [0u8; 1];
    if file.read_at(&mut extra, size)? != 0 { return Err(Error::Failed("cartridge changed during preparation".into())); }
    tell(progress, step, begin + span)?;
    Ok(hex(hash.finalize()))
}

fn sha_file(path: &Path) -> Result<String> {
    let mut f = File::open(path)?;
    let mut h = Sha256::new();
    let mut block = vec![0; MIB as usize];
    loop { let n = f.read(&mut block)?; if n == 0 { break; } h.update(&block[..n]); }
    Ok(hex(h.finalize()))
}

fn clear_file(path: &Path) -> Result<()> {
    match fs::remove_file(path) { Ok(()) => Ok(()), Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(()), Err(e) => Err(e.into()) }
}
fn clear_dir(path: &Path) -> Result<()> {
    match fs::remove_dir_all(path) { Ok(()) => Ok(()), Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(()), Err(e) => Err(e.into()) }
}
fn sync_write(path: &Path, bytes: &[u8]) -> Result<()> {
    let mut f = OpenOptions::new().write(true).create_new(true).open(path)?;
    f.write_all(bytes)?;
    f.sync_all()?;
    Ok(())
}
fn sync_directory(path: &Path) -> Result<()> { File::open(path)?.sync_all().map_err(Into::into) }

fn free_bytes(path: &Path) -> Option<u64> {
    let c = CString::new(path.as_os_str().as_encoded_bytes()).ok()?;
    let mut info = std::mem::MaybeUninit::<libc::statvfs>::uninit();
    if unsafe { libc::statvfs(c.as_ptr(), info.as_mut_ptr()) } != 0 { return None; }
    let info = unsafe { info.assume_init() };
    // u64 on 64-bit Linux, narrower on other targets.
    #[allow(clippy::unnecessary_cast)]
    Some((info.f_bavail as u64).saturating_mul(info.f_frsize as u64))
}
fn room(path: &Path, want: u64) -> Result<()> {
    match free_bytes(path) {
        Some(free) if free < want => Err(Error::NoRoom(want - free)),
        _ => Ok(()),
    }
}
fn used(path: &Path) -> u64 {
    let Ok(items) = fs::read_dir(path) else { return 0; };
    items.flatten().map(|e| {
        if e.file_type().is_ok_and(|t| t.is_file()) { e.metadata().map_or(0, |m| m.len()) }
        else if e.file_type().is_ok_and(|t| t.is_dir()) { used(&e.path()) } else { 0 }
    }).fold(0u64, u64::saturating_add)
}

trait Compiler: Sync {
    /// Two compilers that say the same make the same object from the same C.
    fn id(&self) -> Result<String>;
    fn compile(&self, args: &[String]) -> Result<()>;
    fn link(&self, args: &[String]) -> Result<()>;
}

type CCall = unsafe extern "C" fn(*const *const c_char, c_int, *mut c_char, usize) -> c_int;
struct PhoneCompiler { compile: CCall, link: CCall, id: String }
impl PhoneCompiler {
    fn open(path: &Path) -> Result<Self> {
        let name = CString::new(path.as_os_str().as_encoded_bytes()).map_err(|e| Error::Failed(e.to_string()))?;
        // Never unload LLVM in the compiler process; it owns signal handlers.
        let lib = unsafe { libc::dlopen(name.as_ptr(), libc::RTLD_NOW | libc::RTLD_LOCAL) };
        if lib.is_null() { return Err(Error::Failed("the phone compiler library could not be loaded".into())); }
        let symbol = |name: &CStr| -> Result<CCall> {
            let ptr = unsafe { libc::dlsym(lib, name.as_ptr()) };
            if ptr.is_null() { return Err(Error::Failed(format!("phone compiler lacks {}", name.to_string_lossy()))); }
            // SAFETY: these names have the published compiler.h ABI.
            Ok(unsafe { std::mem::transmute::<*mut c_void, CCall>(ptr) })
        };
        // compiler.h: what it says of itself. A library that says nothing is known by its bytes.
        let named = unsafe { libc::dlsym(lib, c"ie_cc_id".as_ptr()) };
        let said = if named.is_null() { String::new() } else {
            // SAFETY: the published ABI, a constant string or null.
            let text = unsafe { std::mem::transmute::<*mut c_void, unsafe extern "C" fn() -> *const c_char>(named)() };
            if text.is_null() { String::new() } else { unsafe { CStr::from_ptr(text) }.to_string_lossy().into_owned() }
        };
        let id = if said.is_empty() { format!("library {}", sha_file(path)?) } else { said };
        Ok(Self { compile: symbol(c"ie_cc_compile")?, link: symbol(c"ie_cc_link")?, id })
    }
    fn call(f: CCall, args: &[String]) -> Result<()> {
        let strings = args.iter().map(|s| CString::new(s.as_bytes()).map_err(|e| Error::Failed(e.to_string()))).collect::<Result<Vec<_>>>()?;
        let pointers: Vec<_> = strings.iter().map(|s| s.as_ptr()).collect();
        let mut message = [0u8; 4096];
        let code = unsafe { f(pointers.as_ptr(), pointers.len() as c_int, message.as_mut_ptr().cast(), message.len()) };
        if code != 0 {
            let len = message.iter().position(|&b| b == 0).unwrap_or(message.len());
            return Err(Error::Failed(String::from_utf8_lossy(&message[..len]).into_owned()));
        }
        Ok(())
    }
}
impl Compiler for PhoneCompiler {
    fn id(&self) -> Result<String> { Ok(self.id.clone()) }
    fn compile(&self, args: &[String]) -> Result<()> { Self::call(self.compile, args) }
    fn link(&self, args: &[String]) -> Result<()> { Self::call(self.link, args) }
}

fn text(path: &Path) -> Result<String> {
    if fs::metadata(path)?.len() > MIB { return Err(Error::Failed("kit descriptor exceeds size limit".into())); }
    Ok(fs::read_to_string(path)?)
}
fn path_string(path: &Path) -> Result<String> {
    path.to_str().map(str::to_owned).ok_or_else(|| Error::Failed("non-UTF8 preparation path".into()))
}
fn args_from(pack: &Path, work: &Path, filename: &str) -> Result<Vec<String>> {
    let pack_path = path_string(pack)?;
    let generated = path_string(&work.join("gen"))?;
    let out = path_string(&work.join("linked.so"))?;
    let list = path_string(&work.join("objects.rsp"))?;
    Ok(text(&pack.join(filename))?.lines().filter(|l| !l.is_empty()).map(|l| l.replace("{pack}", &pack_path)
        .replace("{gen}", &generated).replace("{out}", &out).replace("{objects}", &list)).collect())
}

fn source_files(pack: &Path, work: &Path) -> Result<Vec<PathBuf>> {
    let mut sources = Vec::new();
    for item in fs::read_dir(work.join("gen"))? {
        let e = item?;
        let p = e.path();
        if e.file_type()?.is_file() && p.extension().is_some_and(|e| e == "c") { sources.push(p); }
    }
    if sources.is_empty() { return Err(Error::Failed("the recompiler generated no C files".into())); }
    sources.extend([pack.join("module.c"), pack.join("arm_ops.c")]);
    sources.sort_by(|a,b| b.metadata().map_or(0, |m| m.len()).cmp(&a.metadata().map_or(0, |m| m.len())).then_with(|| a.cmp(b)));
    Ok(sources)
}

/// Each edition has its own objects: preparing one leaves the others'.
fn objects_of(work: &Path, edition: &Edition) -> PathBuf { work.join("obj").join(&edition.id) }
fn object_path(folder: &Path, source: &Path) -> Result<PathBuf> {
    let stem = source.file_stem().ok_or_else(|| Error::Failed("source has no filename".into()))?;
    Ok(folder.join(stem).with_extension("o"))
}
fn elf_object(path: &Path) -> bool {
    let mut header = [0u8; 20];
    File::open(path).and_then(|mut f| f.read_exact(&mut header)).is_ok() &&
        &header[..6] == b"\x7fELF\x02\x01" && u16::from_le_bytes([header[16],header[17]]) == 1 &&
        u16::from_le_bytes([header[18],header[19]]) == 183
}

#[allow(clippy::too_many_arguments)]
fn compile_files(compiler: &dyn Compiler, pack: &Path, work: &Path, folder: &Path, jobs: usize, attempt: u8,
                 progress: &mut Progress<'_>, measured: &mut CompileProgress<'_>) -> Result<(Vec<PathBuf>, u64)> {
    use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
    use std::sync::mpsc;
    use std::time::Duration;
    let sources = source_files(pack, work)?;
    let objects = sources.iter().map(|p| object_path(folder,p)).collect::<Result<Vec<_>>>()?;
    if objects.iter().collect::<std::collections::HashSet<_>>().len() != objects.len() {
        return Err(Error::Failed("duplicate generated object names".into()));
    }
    let sizes = sources.iter().map(|p| p.metadata().map(|m| m.len())).collect::<io::Result<Vec<_>>>()?;
    let all = sizes.iter().try_fold(0u64, |sum, &size| sum.checked_add(size))
        .ok_or_else(|| Error::Failed("generated source inventory too large".into()))?;
    let mut measurement = CompileMeasurement { attempt, ..CompileMeasurement::new(sources.len() as u64, all) };
    // Exact denominator before the first worker, including the two wrappers.
    tell_compile(progress, measured, measurement)?;
    fs::create_dir_all(folder)?;
    for p in [work.join("obj").as_path(), folder] {
        if !fs::symlink_metadata(p)?.is_dir() { return Err(Error::Failed("invalid object directory".into())); }
    }
    let inputs = kept::Inputs::read(&compiler.id()?, pack, work)?;
    let flags = args_from(pack, work, "compile.txt")?;
    let next = AtomicUsize::new(0);
    let stop = AtomicBool::new(false);
    let (tx,rx) = mpsc::channel::<Result<(u64, bool)>>();
    let mut error = None;
    std::thread::scope(|scope| {
        for _ in 0..jobs.clamp(1,2) {
            let tx = tx.clone();
            let sources = &sources; let objects = &objects; let sizes = &sizes; let flags = &flags; let inputs = &inputs;
            let next = &next; let stop = &stop;
            scope.spawn(move || {
                while !stop.load(Ordering::Relaxed) {
                    let n = next.fetch_add(1, Ordering::Relaxed);
                    if n >= sources.len() { break; }
                    let result = (|| {
                        if sources[n].metadata()?.len() != sizes[n] {
                            return Err(Error::Failed("generated source inventory changed".into()));
                        }
                        let id = inputs.of(&sources[n])?;
                        let reused = elf_object(&objects[n]) && kept::valid(&objects[n], &id);
                        if !reused {
                            // Android can kill the compiler process in the middle of
                            // a write. Never treat a partial ELF header as a cached object.
                            room(work, COMPILE_ROOM)?;
                            let part = objects[n].with_extension("o.part");
                            kept::forget(&objects[n])?;
                            clear_file(&part)?;
                            let mut args = flags.clone();
                            args.extend(["-c".into(), path_string(&sources[n])?, "-o".into(), path_string(&part)?]);
                            compiler.compile(&args)?;
                            if !elf_object(&part) { return Err(Error::Failed("compiler did not produce an ARM64 object".into())); }
                            File::open(&part)?.sync_all()?;
                            fs::rename(&part, &objects[n])?;
                            if inputs.of(&sources[n])? != id {
                                return Err(Error::Failed("generated source changed during compilation".into()));
                            }
                            kept::remember(&objects[n], &id)?;
                            sync_directory(folder)?;
                        }
                        if sources[n].metadata()?.len() != sizes[n] {
                            return Err(Error::Failed("generated source inventory changed".into()));
                        }
                        Ok((sizes[n], reused))
                    })();
                    if result.is_err() { stop.store(true, Ordering::Relaxed); }
                    if tx.send(result).is_err() { break; }
                }
            });
        }
        drop(tx);
        loop {
            match rx.recv_timeout(Duration::from_millis(200)) {
                Ok(Ok((bytes, reused))) => {
                    if let Err(e) = measurement.complete(bytes, reused) {
                        stop.store(true, Ordering::Relaxed);
                        if error.is_none() { error = Some(e); }
                    }
                }
                Ok(Err(e)) => { stop.store(true, Ordering::Relaxed); if error.is_none() { error = Some(e); } },
                Err(mpsc::RecvTimeoutError::Disconnected) => break,
                Err(mpsc::RecvTimeoutError::Timeout) => {},
            }
            if error.is_none() && tell_compile(progress, measured, measurement).is_err() {
                stop.store(true, Ordering::Relaxed); error = Some(Error::Stopped);
            }
        }
    });
    if let Some(e) = error { return Err(e); }
    if measurement.completed != measurement.total || measurement.source_bytes_done != measurement.source_bytes_total {
        return Err(Error::Failed("incomplete compile inventory".into()));
    }
    tell_compile(progress, measured, measurement)?;
    Ok((objects, measurement.reused))
}

fn link_objects(compiler: &dyn Compiler, pack: &Path, work: &Path, folder: &Path, mut objects: Vec<PathBuf>, progress: &mut Progress<'_>) -> Result<()> {
    tell(progress, STEP_LINK, 0)?;
    objects.sort();
    let mut list = String::new();
    let mut bytes = 0u64;
    for object in &objects {
        let p = path_string(object)?;
        if p.contains(['\n','\r','"','\\']) { return Err(Error::Failed("unsafe response-file path".into())); }
        list.push_str(&format!("\"{p}\"\n"));
        bytes += object.metadata()?.len();
    }
    room(work, bytes)?;
    clear_file(&work.join("objects.rsp"))?;
    sync_write(&work.join("objects.rsp"), list.as_bytes())?;
    clear_file(&work.join("linked.so"))?;
    let linked = args_from(pack,work,"link.txt").and_then(|args| compiler.link(&args))
        .and_then(|()| validate_module(&work.join("linked.so")));
    if let Err(e) = linked {
        // Discard the compiler's own objects after a failed link, not any user files.
        clear_dir(folder)?;
        return Err(e);
    }
    tell(progress, STEP_LINK, 1000)
}

fn validate_module(path: &Path) -> Result<()> {
    let file = File::open(path)?;
    // SAFETY: the in-process linker has returned; no worker writes this file.
    let bytes = unsafe { memmap2::Mmap::map(&file) }?;
    validate_elf(&bytes).map_err(Error::Failed)
}

/// The module must be a loadable ARM64 shared object with 16 KiB-compatible
/// segments and the exported host entry point, not just a file named .so.
fn validate_elf(bytes: &[u8]) -> std::result::Result<(), String> {
    let fail = || "invalid ARM64 3DS game module".to_string();
    let u16at = |a: usize| -> Option<u16> { Some(u16::from_le_bytes(bytes.get(a..a.checked_add(2)?)?.try_into().ok()?)) };
    let u32at = |a: usize| -> Option<u32> { Some(u32::from_le_bytes(bytes.get(a..a.checked_add(4)?)?.try_into().ok()?)) };
    let u64at = |a: usize| -> Option<u64> { Some(u64::from_le_bytes(bytes.get(a..a.checked_add(8)?)?.try_into().ok()?)) };
    if bytes.len() < 64 || &bytes[..6] != b"\x7fELF\x02\x01" || u16at(16) != Some(3) || u16at(18) != Some(183) { return Err(fail()); }
    let ph = usize::try_from(u64at(32).ok_or_else(fail)?).map_err(|_| fail())?;
    let phsize = u16at(54).ok_or_else(fail)? as usize;
    let phcount = u16at(56).ok_or_else(fail)? as usize;
    if phsize < 56 || ph.checked_add(phsize.checked_mul(phcount).ok_or_else(fail)?).is_none_or(|n| n > bytes.len()) { return Err(fail()); }
    let mut loads = 0;
    for n in 0..phcount {
        let a = ph + n * phsize;
        if u32at(a) == Some(1) {
            loads += 1;
            let align = u64at(a+48).ok_or_else(fail)?;
            let offset = u64at(a+8).ok_or_else(fail)?;
            let vaddr = u64at(a+16).ok_or_else(fail)?;
            if align < 16384 || offset % 16384 != vaddr % 16384 { return Err("module is not compatible with 16 KiB pages".into()); }
        }
    }
    if loads == 0 { return Err(fail()); }
    let sh = usize::try_from(u64at(40).ok_or_else(fail)?).map_err(|_| fail())?;
    let shsize = u16at(58).ok_or_else(fail)? as usize;
    let shcount = u16at(60).ok_or_else(fail)? as usize;
    if shsize < 64 || sh.checked_add(shsize.checked_mul(shcount).ok_or_else(fail)?).is_none_or(|n| n > bytes.len()) { return Err(fail()); }
    let section = |n: usize| -> Option<&[u8]> {
        if n >= shcount { return None; }
        let a = sh + n * shsize;
        let start = usize::try_from(u64at(a+24)?).ok()?;
        let size = usize::try_from(u64at(a+32)?).ok()?;
        bytes.get(start..start.checked_add(size)?)
    };
    for n in 0..shcount {
        let a = sh + n * shsize;
        if u32at(a+4) != Some(11) { continue; } // SHT_DYNSYM
        let symbols = section(n).ok_or_else(fail)?;
        let strings = section(u32at(a+40).ok_or_else(fail)? as usize).ok_or_else(fail)?;
        let size = usize::try_from(u64at(a+56).ok_or_else(fail)?).map_err(|_|fail())?;
        if size < 24 { return Err(fail()); }
        for entry in symbols.chunks_exact(size) {
            let at = u32::from_le_bytes(entry[0..4].try_into().unwrap()) as usize;
            let Some(name) = strings.get(at..) else { continue; };
            if name.starts_with(b"clockwork_module\0") && entry[4] >> 4 == 1 && entry[5] & 3 == 0 && entry[6..8] != [0,0] { return Ok(()); }
        }
    }
    Err("3DS module has no exported clockwork_module entry point".into())
}

fn module_descriptor(pack: &Path, edition: &Edition) -> Result<serde_json::Value> {
    let template = text(&pack.join(format!("module-{}.json", edition.id)))?;
    let about: serde_json::Value = serde_json::from_str(&template)?;
    if about["module_id"] != edition.id || about["game_code"] != edition.code || about["engine"] != "3ds" ||
        about["library"] != LIBRARY || about["pak"] != "" || about["pak_sha256"] != "" || about["abi_version"] != 3 ||
        about["host_only"] != true || about["game_id"] != "ie3_eur" || about["abi"] != "arm64-v8a" {
        return Err(Error::Failed("kit module descriptor does not match the cartridge".into()));
    }
    Ok(about)
}

/// Only private, regenerable preparation files. The ready module and the
/// player's cartridge, settings and saves are outside this cleanup set.
/// The objects stay, for the next kit: most of them will do again.
fn clean_finished_work(work: &Path) {
    for name in ["extracted", "gen", "module.part"] { let _ = clear_dir(&work.join(name)); }
    for name in ["stamp", "translation.done", "objects.rsp", "linked.so"] { let _ = clear_file(&work.join(name)); }
}

fn ready_module(pack: &Path, work: &Path, edition: &Edition, cart_hash: &str, progress: &mut Progress<'_>) -> Result<()> {
    tell(progress, STEP_FINISH, 0)?;
    let stage = work.join("module.part");
    let ready = work.join(format!("module-{}", edition.id));
    clear_dir(&stage)?;
    fs::create_dir(&stage)?;
    let mut about = module_descriptor(pack, edition)?;
    about["cartridge_sha256"] = serde_json::Value::String(cart_hash.to_owned());
    about["library_sha256"] = serde_json::Value::String(sha_file(&work.join("linked.so"))?);
    tell(progress, STEP_FINISH, 700)?;
    if about["achievements"] == "achievements/achievements.json" {
        fs::create_dir(stage.join("achievements"))?;
        let path = stage.join("achievements/achievements.json");
        fs::copy(pack.join("achievements/achievements.json"), &path)?;
        File::open(path)?.sync_all()?;
        sync_directory(&stage.join("achievements"))?;
    } else if about["achievements"] != "" { return Err(Error::Failed("invalid kit achievements path".into())); }
    sync_write(&stage.join("module.json"), serde_json::to_string_pretty(&about)?.as_bytes())?;
    // Move only the generated library, never the cartridge or its extracted files.
    fs::rename(work.join("linked.so"), stage.join(LIBRARY))?;
    File::open(stage.join(LIBRARY))?.sync_all()?;
    sync_directory(&stage)?;
    // A previous pending result must be installed before replacing it.
    if ready.exists() { return Err(Error::Failed("install the previously prepared module first".into())); }
    fs::rename(&stage, &ready)?;
    sync_directory(work)?;
    // ModuleStore now sees a complete result. Work files are private scratch only.
    clean_finished_work(work);
    let _ = progress(STEP_FINISH, 1000);
    Ok(())
}

/// The generation marker covers the actual C/header contents. A crash or
/// truncated source cannot turn into a cache hit on the next preparation.
fn generated_manifest(work: &Path, marker: &str, sync: bool) -> Result<String> {
    let mut files = fs::read_dir(work.join("gen"))?.collect::<io::Result<Vec<_>>>()?;
    files.sort_by_key(|e| e.file_name());
    let mut manifest = marker.to_string();
    let mut c = 0;
    for e in files {
        let p = e.path();
        if !e.file_type()?.is_file() || !p.extension().is_some_and(|x| x == "c" || x == "h") {
            return Err(Error::Failed("unexpected generated file".into()));
        }
        if p.extension().is_some_and(|x| x == "c") { c += 1; }
        if sync { File::open(&p)?.sync_all()?; }
        let name = e.file_name();
        let name = name.to_str().ok_or_else(|| Error::Failed("invalid generated filename".into()))?;
        if name.contains(['\n','\r','\t']) { return Err(Error::Failed("invalid generated filename".into())); }
        manifest.push_str(&format!("{}\t{}\n", sha_file(&p)?, name));
    }
    if c == 0 { return Err(Error::Failed("empty generated code".into())); }
    if sync { sync_directory(&work.join("gen"))?; }
    Ok(manifest)
}

#[cfg(test)]
fn prepare(compiler: &dyn Compiler, pack: &Path, fd: RawFd, work: &Path, kit_sha: &str, jobs: usize, progress: &mut Progress<'_>) -> Result<()> {
    prepare_measured(compiler, pack, fd, work, kit_sha, jobs, progress, &mut |_| true)
}

#[allow(clippy::too_many_arguments)]
fn prepare_measured(compiler: &dyn Compiler, pack: &Path, fd: RawFd, work: &Path, kit_sha: &str, jobs: usize,
                    progress: &mut Progress<'_>, measured: &mut CompileProgress<'_>) -> Result<()> {
    if !is_sha(kit_sha) { return Err(Error::Failed("invalid pinned kit fingerprint".into())); }
    tell(progress, STEP_READ, 0)?;
    let (file, size) = cartridge(fd)?;
    let edition = identify(&file, size)?;
    let cart_hash = hash_cartridge(&file, size, progress, STEP_READ, 0, 1000)?;
    fs::create_dir_all(work)?;
    let marker = format!("{FORMAT}\n{kit_sha}\n{}\n{cart_hash}\n", edition.code);
    match pending_ready::recover(work, &edition.id, module_descriptor(pack, &edition)?, &cart_hash, validate_elf)? {
        pending_ready::Outcome::Ready => {
            // Recovery after an app/process stop immediately after atomic
            // module publication, before the scratch could be cleared.
            if fs::read_to_string(work.join("stamp")).is_ok_and(|s| s == marker) {
                clean_finished_work(work);
            }
            let _ = progress(STEP_FINISH,1000);
            return Ok(());
        }
        // A proven invalid or different-cartridge generated result has been
        // retained atomically outside the ready inventory. Never overwrite
        // an installed module or touch player data here.
        pending_ready::Outcome::Archived | pending_ready::Outcome::Missing => {}
    }
    let same = fs::read_to_string(work.join("stamp")).is_ok_and(|s| s == marker);
    if !same {
        for name in ["extracted", "gen"] { clear_dir(&work.join(name))?; }
        for name in ["stamp", "translation.done", "objects.rsp", "linked.so"] { clear_file(&work.join(name))?; }
        sync_write(&work.join("stamp"), marker.as_bytes())?;
    }
    clear_dir(&work.join("module.part"))?;
    let used = used(&work.join("gen")).saturating_add(used(&objects_of(work, &edition)));
    room(work, WORK_ROOM.saturating_sub(used.min(WORK_ROOM)))?;
    let generated = fs::read_to_string(work.join("translation.done")).ok();
    let cache_ok = generated.is_some_and(|saved| generated_manifest(work, &marker, false).is_ok_and(|actual| actual == saved));
    if !cache_ok {
        clear_file(&work.join("translation.done"))?;
        // A cancelled or interrupted generation is not a cache hit. The old
        // generated code must never be reused with a different cartridge/kit.
        // An object says itself what it was made from (kept.rs).
        for name in ["extracted", "gen"] { clear_dir(&work.join(name))?; }
        tell(progress, STEP_TRANSLATE, 0)?;
        {
            let map = map_cartridge(&file, size)?;
            ctrx::unpack_bytes(&map, &work.join("extracted"), true, &mut || checkpoint(progress, STEP_TRANSLATE, 0))?;
        }
        recomp::emit_phone(&work.join("extracted"), &work.join("gen"), &mut |p| checkpoint(progress, STEP_TRANSLATE, 50 + p * 850 / 1000))?;
        // As on PC, a mutable provider cannot change the image while it is being decoded.
        if hash_cartridge(&file, size, progress, STEP_TRANSLATE,900,100)? != cart_hash {
            clear_dir(&work.join("gen"))?;
            return Err(Error::Failed("cartridge changed during preparation".into()));
        }
        let manifest = generated_manifest(work, &marker, true)?;
        sync_write(&work.join("translation.done"), manifest.as_bytes())?;
        sync_directory(work)?;
        clear_dir(&work.join("extracted"))?;
    } else { tell(progress, STEP_TRANSLATE,1000)?; }
    let folder = objects_of(work, &edition);
    let (objects, reused) = compile_files(compiler,pack,work,&folder,jobs,1,progress,measured)?;
    match link_objects(compiler,pack,work,&folder,objects.clone(),progress) {
        // The doubt is on the objects kept from before: once, everything is compiled again.
        Err(Error::Failed(_)) if reused > 0 => {
            clear_dir(&folder)?;
            compile_files(compiler,pack,work,&folder,jobs,2,progress,measured)?;
            link_objects(compiler,pack,work,&folder,objects.clone(),progress)?;
        }
        linked => linked?,
    }
    kept::keep_only(&folder, &objects);
    ready_module(pack,work,&edition,&cart_hash,progress)
}

fn finish_result(result: Result<()>, work: &Path) -> (c_int, String) {
    match result {
        Ok(()) => (DONE, String::new()),
        Err(Error::Stopped) => (STOPPED, String::new()),
        Err(Error::Unknown) => (UNKNOWN_CARTRIDGE, String::new()),
        Err(Error::LocalFileRequired) => (LOCAL_FILE_REQUIRED, String::new()),
        Err(Error::NoRoom(bytes)) => (NO_ROOM, (bytes.div_ceil(MIB)).to_string()),
        Err(Error::Failed(message)) => {
            match free_bytes(work) {
                Some(free) if free < 16 * MIB => (NO_ROOM, (WORK_ROOM - free).div_ceil(MIB).to_string()),
                _ => (FAILED, message),
            }
        }
    }
}

#[cfg(target_os = "android")]
mod android;

#[cfg(test)]
mod tests;

/// Testable native entry point, with the same compiler/FD/progress contract as
/// JNI. The app supplies only private paths and the verified kit fingerprint.
#[repr(C)]
pub struct PrepareRequest {
    pub compiler: *const c_char,
    pub pack: *const c_char,
    pub fd: c_int,
    pub work: *const c_char,
    pub kit_sha: *const c_char,
    pub jobs: c_int,
    pub progress: Option<unsafe extern "C" fn(*mut c_void, c_int, c_int) -> c_int>,
    pub user: *mut c_void,
}

/// # Safety
/// The request and its strings must remain readable for the entire call, the
/// FD must refer to the caller's cartridge, and `message` must point to `size`
/// writable bytes (or be null). The callback must not unwind across C.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ie3_prepare_local(req: *const PrepareRequest, message: *mut c_char, size: usize) -> c_int {
    unsafe { ie3_prepare_local_measured(req, None, message, size) }
}

/// Optional exact compile measurements. Same caller/thread safety and request
/// layout as ie3_prepare_local. The callback reports attempt (1, or 2), unit counts and
/// completed/total source lengths; a reused object is fully verified, so cache_verified=1.
pub type MeasuredCallback = unsafe extern "C" fn(*mut c_void, c_int, u64, u64, u64, u64, u64, c_int) -> c_int;

/// # Safety
/// Same request, pointer and no-unwind requirements as ie3_prepare_local.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn ie3_prepare_local_measured(req: *const PrepareRequest, measured: Option<MeasuredCallback>,
                                                   message: *mut c_char, size: usize) -> c_int {
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let req = unsafe { req.as_ref() }.ok_or_else(|| Error::Failed("missing preparation request".into()))?;
        let string = |p: *const c_char| -> Result<&str> {
            if p.is_null() { return Err(Error::Failed("missing preparation path".into())); }
            unsafe { CStr::from_ptr(p) }.to_str().map_err(|e| Error::Failed(e.to_string()))
        };
        let work = Path::new(string(req.work)?);
        let compiler = PhoneCompiler::open(Path::new(string(req.compiler)?))?;
        let mut progress = |step, done| req.progress.is_none_or(|f| unsafe { f(req.user,step,done as c_int) == 0 });
        let mut compile = |m: CompileMeasurement| measured.is_none_or(|f| unsafe {
            f(req.user,m.attempt.into(),m.completed,m.total,m.reused,m.source_bytes_done,m.source_bytes_total,1) == 0
        });
        Ok::<_, Error>(finish_result(prepare_measured(&compiler,Path::new(string(req.pack)?),req.fd,work,string(req.kit_sha)?,req.jobs.clamp(1,2) as usize,&mut progress,&mut compile), work))
    }));
    let (code, said) = match result {
        Ok(Ok(value)) => value,
        Ok(Err(Error::Failed(text))) => (FAILED,text),
        _ => (FAILED,"3DS preparation stopped unexpectedly".into()),
    };
    if !message.is_null() && size > 0 {
        let mut n = said.len().min(size - 1);
        while !said.is_char_boundary(n) { n -= 1; }
        unsafe {
            std::ptr::copy_nonoverlapping(said.as_ptr(), message.cast(), n);
            *message.add(n) = 0;
        }
    }
    code
}
