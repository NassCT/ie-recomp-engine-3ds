//! Recovery of an uninstalled, generated ready directory in the compiler's
//! private per-kit/per-game work directory. Never operates on ModuleStore or
//! player data. Distinguish proven invalid output from ambiguous I/O failure.
use sha2::{Digest, Sha256};
use std::ffi::CString;
use std::fs::{File, OpenOptions};
use std::io::{self, Read};
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::unix::fs::{MetadataExt, OpenOptionsExt};
use std::path::Path;
use std::sync::atomic::{AtomicU64, Ordering};
use std::time::{SystemTime, UNIX_EPOCH};

const MAX_MANIFEST: u64 = 1024 * 1024;
const LIBRARY: &str = "libie3_eur.so";
const ARCHIVE: &str = "rejected-ready";
static NEXT_ARCHIVE: AtomicU64 = AtomicU64::new(0);

#[derive(Debug, PartialEq, Eq)]
pub(super) enum Outcome { Missing, Ready, Archived }

fn problem(message: &'static str) -> io::Error { io::Error::other(message) }
fn component(name: &str) -> io::Result<CString> {
    if name.is_empty() || name.len() > 160 || !name.bytes().all(|b| b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.'))
        || name == "." || name == ".." { return Err(problem("unsafe ready directory component")); }
    CString::new(name).map_err(|_| problem("unsafe ready directory component"))
}

/// The supplied work path is the app's private workspace. All children are
/// accessed by a held directory descriptor; no descendant symlink is followed.
fn open_work(work: &Path) -> io::Result<File> {
    OpenOptions::new().read(true).custom_flags(libc::O_DIRECTORY | libc::O_NOFOLLOW).open(work)
}
fn open_child(parent: &File, name: &str, directory: bool) -> io::Result<Option<File>> {
    let name = component(name)?;
    let flags = libc::O_RDONLY | libc::O_CLOEXEC | libc::O_NOFOLLOW | libc::O_NONBLOCK
        | if directory { libc::O_DIRECTORY } else { 0 };
    // SAFETY: parent is an owned open directory and name is one C component.
    let fd = unsafe { libc::openat(parent.as_raw_fd(), name.as_ptr(), flags) };
    if fd < 0 {
        let error = io::Error::last_os_error();
        return if error.kind() == io::ErrorKind::NotFound { Ok(None) } else { Err(error) };
    }
    // SAFETY: openat returned a new descriptor owned by this function.
    let file = unsafe { File::from_raw_fd(fd) };
    let metadata = file.metadata()?;
    if (directory && !metadata.is_dir()) || (!directory && !metadata.is_file()) {
        return Err(problem("unsafe entry in generated ready directory"));
    }
    Ok(Some(file))
}
fn ensure_directory(parent: &File, name: &str) -> io::Result<File> {
    let child = component(name)?;
    // SAFETY: held parent fd, validated single component and private mode.
    if unsafe { libc::mkdirat(parent.as_raw_fd(), child.as_ptr(), 0o700) } == 0 {
        parent.sync_all()?;
    } else {
        let e = io::Error::last_os_error();
        if e.kind() != io::ErrorKind::AlreadyExists { return Err(e); }
    }
    open_child(parent, name, true)?.ok_or_else(|| problem("archive directory disappeared"))
}

/// No fallback to ordinary rename: an existing destination must never be
/// overwritten, even if a concurrent attempt picked the same unique name.
fn move_no_replace(from: &File, old: &str, to: &File, new: &str) -> io::Result<()> {
    let old = component(old)?;
    let new = component(new)?;
    // SAFETY: both owned directory fds and C components live for syscall.
    let rc = unsafe { libc::syscall(libc::SYS_renameat2, from.as_raw_fd(), old.as_ptr(),
                                    to.as_raw_fd(), new.as_ptr(), libc::RENAME_NOREPLACE) };
    if rc == 0 { Ok(()) } else { Err(io::Error::last_os_error()) }
}

fn same_inode(a: &File, b: &File) -> io::Result<bool> {
    let a = a.metadata()?;
    let b = b.metadata()?;
    Ok(a.dev() == b.dev() && a.ino() == b.ino())
}

fn archive_ready(work: &File, name: &str, edition: &str, inspected: &File) -> io::Result<()> {
    // The Java service's existing process-independent lease permits only one
    // compiler. Still refuse if an entry changed since its inspection.
    let now = open_child(work, name, true)?.ok_or_else(|| problem("ready result disappeared"))?;
    if !same_inode(&now, inspected)? { return Err(problem("ready result changed during inspection")); }
    let rejected = ensure_directory(work, ARCHIVE)?;
    let edition = ensure_directory(&rejected, edition)?;
    for _ in 0..128 {
        let stamp = SystemTime::now().duration_since(UNIX_EPOCH).unwrap_or_default().as_nanos();
        let unique = format!("{}-{}-{}", stamp, std::process::id(), NEXT_ARCHIVE.fetch_add(1, Ordering::Relaxed));
        match move_no_replace(work, name, &edition, &unique) {
            Ok(()) => {
                // A failed sync does not undo the move or remove the archive.
                // Stop this attempt, and let an explicit retry proceed.
                edition.sync_all()?;
                work.sync_all()?;
                return Ok(());
            }
            Err(e) if e.kind() == io::ErrorKind::AlreadyExists => continue,
            Err(e) => return Err(e),
        }
    }
    Err(problem("could not reserve a unique rejected ready result"))
}

#[derive(Debug, PartialEq, Eq)]
enum Verdict { Valid, Reject }

fn validate_ready(ready: &File, mut expected: serde_json::Value, cart_hash: &str,
                  validate_elf: impl Fn(&[u8]) -> std::result::Result<(), String>) -> io::Result<Verdict> {
    // Missing generated children, invalid JSON/digests and structurally bad
    // ELF are certified defects. Permission errors, symlinks, unavailable
    // mappings, read errors and template disagreements remain blocked.
    let manifest = match open_child(ready, "module.json", false)? {
        Some(f) => f, None => return Ok(Verdict::Reject),
    };
    let mut bytes = Vec::new();
    manifest.take(MAX_MANIFEST + 1).read_to_end(&mut bytes)?;
    if bytes.len() as u64 > MAX_MANIFEST { return Ok(Verdict::Reject); }
    let actual: serde_json::Value = match serde_json::from_slice(&bytes) {
        Ok(value) => value, Err(_) => return Ok(Verdict::Reject),
    };
    if !actual.is_object() { return Ok(Verdict::Reject); }
    let library = match open_child(ready, LIBRARY, false)? {
        Some(f) => f, None => return Ok(Verdict::Reject),
    };
    if library.metadata()?.len() == 0 { return Ok(Verdict::Reject); }
    // SAFETY: generated private result is not written by any concurrent
    // worker while the compiler owns the preparation lease.
    let mapped = unsafe { memmap2::Mmap::map(&library) }?;
    let digest = format!("{:x}", Sha256::digest(&mapped[..]));
    if actual["cartridge_sha256"].as_str() != Some(cart_hash) || actual["library_sha256"].as_str() != Some(digest.as_str())
        || validate_elf(&mapped).is_err() { return Ok(Verdict::Reject); }
    expected["cartridge_sha256"] = serde_json::Value::String(cart_hash.to_owned());
    expected["library_sha256"] = serde_json::Value::String(digest);
    // A changed template under the same kit fingerprint is ambiguous. Do not
    // archive a result just because the supplied template now disagrees.
    if actual != expected { return Err(problem("previous ready module disagrees with the verified kit descriptor")); }
    Ok(Verdict::Valid)
}

pub(super) fn recover(work: &Path, edition: &str, expected: serde_json::Value, cart_hash: &str,
                      validate_elf: impl Fn(&[u8]) -> std::result::Result<(), String>) -> io::Result<Outcome> {
    let work = open_work(work)?;
    // The edition comes from the fixed recognised cartridge table. Validate
    // again before forming a path component, including archive ancestry.
    component(edition)?;
    let name = format!("module-{edition}");
    let Some(ready) = open_child(&work, &name, true)? else { return Ok(Outcome::Missing); };
    if validate_ready(&ready, expected, cart_hash, validate_elf)? == Verdict::Valid { return Ok(Outcome::Ready); }
    archive_ready(&work, &name, edition, &ready)?;
    Ok(Outcome::Archived)
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;
    use std::os::unix::fs::symlink;
    use std::path::PathBuf;
    use std::sync::{Arc, Barrier};

    const EDITION: &str = "ie3ogre";
    const MODULE: &str = "module-ie3ogre";
    const CART: &str = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    const OTHER: &str = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    const OBJECT: &[u8] = b"synthetic correct ELF structural fixture";
    fn expected() -> serde_json::Value { serde_json::json!({"module_id": EDITION, "engine_version":"0.1.0"}) }
    fn validator(data: &[u8]) -> std::result::Result<(), String> {
        if data == OBJECT { Ok(()) } else { Err("synthetic invalid object".into()) }
    }
    struct Temp(PathBuf);
    impl Temp {
        fn new() -> Self {
            let p = std::env::temp_dir().join(format!("ie3-pending-recovery-{}-{}", std::process::id(), NEXT_ARCHIVE.fetch_add(1, Ordering::Relaxed)));
            fs::create_dir(&p).unwrap(); Self(p)
        }
        fn path(&self) -> &Path { &self.0 }
    }
    impl Drop for Temp { fn drop(&mut self) { fs::remove_dir_all(&self.0).unwrap(); } }
    fn ready(root: &Path, cart: &str, library: &[u8]) -> PathBuf {
        let pending = root.join(MODULE);
        fs::create_dir(&pending).unwrap();
        let mut m = expected();
        m["cartridge_sha256"] = serde_json::json!(cart);
        m["library_sha256"] = serde_json::json!(format!("{:x}", Sha256::digest(library)));
        fs::write(pending.join("module.json"), serde_json::to_vec(&m).unwrap()).unwrap();
        fs::write(pending.join(LIBRARY), library).unwrap();
        pending
    }
    fn recover_fixture(root: &Path) -> io::Result<Outcome> { recover(root, EDITION, expected(), CART, validator) }
    fn archived(root: &Path) -> Vec<PathBuf> {
        let dir = root.join(ARCHIVE).join(EDITION);
        if !dir.exists() { return vec![]; }
        fs::read_dir(dir).unwrap().map(|e| e.unwrap().path()).collect()
    }
    #[test]
    fn exact_ready_is_reused_and_absence_is_not_archived() {
        let root = Temp::new();
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Missing);
        let module = ready(root.path(), CART, OBJECT);
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Ready);
        assert_eq!(fs::read(module.join(LIBRARY)).unwrap(), OBJECT);
        assert!(archived(root.path()).is_empty());
    }
    #[test]
    fn other_cartridge_retained_and_retry_after_archive_is_safe() {
        let root = Temp::new();
        let module = ready(root.path(), OTHER, OBJECT);
        let manifest = fs::read(module.join("module.json")).unwrap();
        let before = fs::metadata(&module).unwrap().ino();
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Archived);
        let old = archived(root.path()).pop().unwrap();
        assert_eq!(fs::metadata(&old).unwrap().ino(), before, "moved, not copied");
        assert_eq!(fs::read(old.join("module.json")).unwrap(), manifest);
        assert_eq!(fs::read(old.join(LIBRARY)).unwrap(), OBJECT);
        assert!(!module.exists());
        // Simulates interruption immediately after archive, then explicit retry.
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Missing);
        ready(root.path(), CART, OBJECT);
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Ready);
        assert_eq!(archived(root.path()), vec![old]);
    }
    #[test]
    fn proven_missing_corrupt_or_digest_mismatch_retained() {
        for case in 0..4 {
            let root = Temp::new();
            let module = ready(root.path(), CART, if case == 3 { b"bad header" } else { OBJECT });
            match case {
                0 => fs::remove_file(module.join("module.json")).unwrap(), // synthetic missing manifest
                1 => fs::write(module.join("module.json"), b"not json").unwrap(),
                2 => fs::write(module.join(LIBRARY), b"modified despite same expected manifest").unwrap(),
                _ => {}
            }
            assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Archived, "case {case}");
            assert_eq!(archived(root.path()).len(), 1);
            assert!(!module.exists());
        }
    }
    #[test]
    fn unsafe_or_ambiguous_never_moved() {
        let root = Temp::new();
        let module = ready(root.path(), CART, OBJECT);
        let mut changed = expected(); changed["engine_version"] = serde_json::json!("0.2.0");
        assert!(recover(root.path(), EDITION, changed, CART, validator).is_err());
        assert!(module.exists()); assert!(archived(root.path()).is_empty());
        // An unsafe/ambiguous file access is not a certified corruption.
        let outside = root.path().join("outside"); fs::write(&outside, b"untouched").unwrap();
        fs::remove_file(module.join("module.json")).unwrap();
        symlink(&outside, module.join("module.json")).unwrap();
        assert!(recover_fixture(root.path()).is_err());
        assert!(module.exists()); assert!(archived(root.path()).is_empty());
        assert_eq!(fs::read(outside).unwrap(), b"untouched");
    }
    #[test]
    fn archive_parent_symlink_and_module_symlink_are_refused() {
        let root = Temp::new(); let outside = root.path().join("outside"); fs::create_dir(&outside).unwrap();
        let module = ready(root.path(), OTHER, OBJECT);
        symlink(&outside, root.path().join(ARCHIVE)).unwrap();
        assert!(recover_fixture(root.path()).is_err());
        assert!(module.exists() && fs::read_dir(&outside).unwrap().next().is_none());
        fs::remove_file(root.path().join(ARCHIVE)).unwrap();
        fs::rename(&module, outside.join(MODULE)).unwrap(); symlink(outside.join(MODULE), &module).unwrap();
        assert!(recover_fixture(root.path()).is_err());
        assert!(outside.join(MODULE).exists());
        assert!(recover(root.path(), "../bad", expected(), CART, validator).is_err());
    }
    #[test]
    fn no_overwrite_even_if_name_already_exists() {
        let root = Temp::new();
        let module = ready(root.path(), OTHER, OBJECT);
        let work = open_work(root.path()).unwrap();
        let rejected = ensure_directory(&work, ARCHIVE).unwrap();
        let edition = ensure_directory(&rejected, EDITION).unwrap();
        let old = root.path().join(ARCHIVE).join(EDITION).join("collision");
        fs::create_dir(&old).unwrap(); fs::write(old.join("marker"), b"old").unwrap();
        let e = move_no_replace(&work, MODULE, &edition, "collision").unwrap_err();
        assert_eq!(e.kind(), io::ErrorKind::AlreadyExists);
        assert!(module.exists()); assert_eq!(fs::read(old.join("marker")).unwrap(), b"old");
        assert_eq!(recover_fixture(root.path()).unwrap(), Outcome::Archived);
        assert_eq!(archived(root.path()).len(), 2);
    }
    #[test]
    fn concurrent_recovery_never_duplicates_or_replaces_result() {
        let root = Temp::new(); ready(root.path(), OTHER, OBJECT);
        let barrier = Arc::new(Barrier::new(2));
        let path = root.path();
        std::thread::scope(|s| {
            let a = barrier.clone(); let b = barrier.clone();
            let x = s.spawn(move || { a.wait(); recover_fixture(path) });
            let y = s.spawn(move || { b.wait(); recover_fixture(path) });
            let outcomes = [x.join().unwrap(), y.join().unwrap()];
            assert_eq!(outcomes.iter().filter(|o| matches!(o, Ok(Outcome::Archived))).count(), 1);
        });
        let entries = archived(root.path()); assert_eq!(entries.len(), 1);
        assert_eq!(fs::read(entries[0].join(LIBRARY)).unwrap(), OBJECT);
        assert!(!root.path().join(MODULE).exists());
    }
}
