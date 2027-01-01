//! The objects of a game, kept in the private work directory from one kit to the next
//! (`obj/<module id>/<name>.o`, and beside each, `<name>.id`).
//!
//! A new version of the app brings a new kit, and the game was compiled whole again, though most
//! of its C comes out the same. An object is taken again only when the compiler, its options, the
//! headers and its C are the same, and when its bytes are those that were written. Anything else,
//! or any doubt, compiles the file.
use super::{Error, Result, clear_file, hex, sha_file, sync_write};
use sha2::{Digest, Sha256};
use std::collections::{HashMap, HashSet};
use std::fs;
use std::path::{Path, PathBuf};

const FORMAT: &str = "ie3-object-1";

fn is_word(b: u8) -> bool { b.is_ascii_alphanumeric() || b == b'_' || b == b'$' || b >= 0x80 }
fn words(text: &[u8]) -> impl Iterator<Item = &[u8]> { text.split(|b| !is_word(*b)).filter(|w| !w.is_empty()) }

/// The name in a line that only declares a function: `void name(Type argument);`.
fn declared(line: &[u8]) -> Option<&[u8]> {
    let rest = line.strip_prefix(b"void ")?.strip_suffix(b");\n")?;
    let name = &rest[..rest.iter().position(|b| !is_word(*b))?];
    let arguments = rest[name.len()..].strip_prefix(b"(")?;
    (!name.is_empty() && arguments.iter().all(|b| is_word(*b) || b" &*:,".contains(b))).then_some(name)
}

/// The lines that only declare a function, each with its name. Not one after a line that goes on
/// in the next (`static`, an attribute): what was before it would then apply to another.
fn declarations<'a>(lines: &[&'a [u8]]) -> Vec<Option<&'a [u8]>> {
    let mut whole = true;
    lines.iter().map(|line| {
        let found = if whole { declared(line) } else { None };
        let text = line.trim_ascii();
        if !text.is_empty() {
            whole = matches!(text.last(), Some(b';' | b'{' | b'}')) || (text[0] == b'#' || text.starts_with(b"//")) && text.last() != Some(&b'\\');
        }
        found
    }).collect()
}

fn frame(hash: &mut Sha256, part: &[u8]) {
    hash.update((part.len() as u64).to_le_bytes());
    hash.update(part);
}

/// What every file of a game is compiled with. The generated headers declare all the functions of
/// the game: a file depends only on those it names, for the others make no code. So one function
/// more or less in the game does not change what the other files are made from.
pub(super) struct Inputs {
    common: [u8; 32],
    /// Declarations named nowhere else in the headers: the name, how many other lines come before, the line.
    declarations: Vec<(Vec<u8>, u64, Vec<u8>)>,
}

impl Inputs {
    pub(super) fn read(compiler: &str, pack: &Path, work: &Path) -> Result<Self> {
        if compiler.is_empty() { return Err(Error::Failed("unknown compiler".into())); }
        let mut headers = files(&pack.join("include"))?;
        headers.extend(files(&work.join("gen"))?.into_iter().filter(|p| p.extension().is_some_and(|e| e == "h")));
        // Each text ends its last line, and the files of a folder come in the order of their names.
        let mut text = Vec::new();
        for path in &headers {
            let name = path.file_name().unwrap_or_default().as_encoded_bytes();
            text.extend_from_slice(b"// ");
            text.extend_from_slice(name);
            text.push(b'\n');
            text.extend_from_slice(&fs::read(path)?);
            text.push(b'\n');
        }
        let lines: Vec<&[u8]> = text.split_inclusive(|b| *b == b'\n').collect();
        let declares = declarations(&lines);
        let mut named: HashMap<&[u8], u32> = declares.iter().flatten().map(|n| (*n, 0)).collect();
        for word in words(&text) { if let Some(n) = named.get_mut(word) { *n += 1; } }
        let mut hash = Sha256::new();
        frame(&mut hash, FORMAT.as_bytes());
        frame(&mut hash, compiler.as_bytes());
        frame(&mut hash, &fs::read(pack.join("compile.txt"))?);
        let (mut declarations, mut others) = (Vec::new(), 0u64);
        for (line, name) in lines.into_iter().zip(declares) {
            match name {
                Some(name) if named[name] == 1 => declarations.push((name.to_vec(), others, line.to_vec())),
                _ => { others += 1; frame(&mut hash, line); }
            }
        }
        Ok(Self { common: hash.finalize().into(), declarations })
    }

    /// What the object of this C is made from.
    pub(super) fn of(&self, source: &Path) -> Result<String> {
        let text = fs::read(source)?;
        let named: HashSet<&[u8]> = words(&text).collect();
        let mut hash = Sha256::new();
        hash.update(self.common);
        for (name, at, line) in &self.declarations {
            if named.contains(name.as_slice()) { hash.update(at.to_le_bytes()); frame(&mut hash, line); }
        }
        frame(&mut hash, b"source");
        frame(&mut hash, &text);
        Ok(hex(hash.finalize()))
    }
}

/// The files under a folder, in order. Links are refused: what they name could change alone.
fn files(folder: &Path) -> Result<Vec<PathBuf>> {
    let mut out = Vec::new();
    let mut items = match fs::read_dir(folder) {
        Ok(items) => items.collect::<std::io::Result<Vec<_>>>()?,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(out),
        Err(e) => return Err(e.into()),
    };
    items.sort_by_key(|e| e.file_name());
    for e in items {
        let kind = e.file_type()?;
        if kind.is_dir() { out.extend(files(&e.path())?); }
        else if kind.is_file() { out.push(e.path()); }
        else { return Err(Error::Failed("unexpected entry in the kit".into())); }
    }
    Ok(out)
}

fn record(object: &Path) -> PathBuf { object.with_extension("id") }

/// Whether this very object was made from `inputs`.
pub(super) fn valid(object: &Path, inputs: &str) -> bool {
    let plain = |p: &Path| fs::symlink_metadata(p).is_ok_and(|m| m.is_file() && m.len() > 0);
    plain(object) && plain(&record(object)) && fs::metadata(record(object)).is_ok_and(|m| m.len() == 130)
        && sha_file(object).is_ok_and(|sum| fs::read_to_string(record(object)).is_ok_and(|said| said == format!("{inputs}\n{sum}\n")))
}

/// Before the object is replaced: one that is cut short must not be taken for it.
pub(super) fn forget(object: &Path) -> Result<()> {
    clear_file(&record(object))?;
    clear_file(object)
}

/// Once the object is whole, and on the disk.
pub(super) fn remember(object: &Path, inputs: &str) -> Result<()> {
    let part = object.with_extension("id.part");
    clear_file(&part)?;
    sync_write(&part, format!("{inputs}\n{}\n", sha_file(object)?).as_bytes())?;
    fs::rename(&part, record(object)).map_err(Into::into)
}

/// The game is made: what it is not made of goes, and the objects of older versions, which were
/// one folder above.
pub(super) fn keep_only(folder: &Path, objects: &[PathBuf]) {
    let used: HashSet<PathBuf> = objects.iter().flat_map(|o| [o.clone(), record(o)]).collect();
    for e in fs::read_dir(folder).into_iter().flatten().flatten() {
        if !used.contains(&e.path()) { let _ = clear_file(&e.path()); }
    }
    for e in folder.parent().and_then(|p| fs::read_dir(p).ok()).into_iter().flatten().flatten() {
        if e.file_type().is_ok_and(|t| !t.is_dir()) { let _ = clear_file(&e.path()); }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn folder(name: &str) -> PathBuf {
        let p = std::env::temp_dir().join(format!("ie3-kept-{}-{name}", std::process::id()));
        let _ = fs::remove_dir_all(&p);
        fs::create_dir_all(p.join("pack/include")).unwrap();
        fs::create_dir_all(p.join("work/gen")).unwrap();
        fs::write(p.join("pack/compile.txt"), "-O2\n").unwrap();
        fs::write(p.join("pack/include/recomp.h"), "typedef struct Ctx Ctx;\n").unwrap();
        fs::write(p.join("work/gen/funcs.h"), "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f2(Ctx *c);\nvoid f3(Ctx *c);\n").unwrap();
        fs::write(p.join("work/gen/a.c"), "#include \"funcs.h\"\nvoid f1(Ctx *c) { f2(c); }\n").unwrap();
        p
    }
    fn id(p: &Path, compiler: &str) -> String {
        Inputs::read(compiler, &p.join("pack"), &p.join("work")).unwrap().of(&p.join("work/gen/a.c")).unwrap()
    }

    #[test]
    fn an_object_depends_on_what_makes_it() {
        let p = folder("inputs");
        let first = id(&p, "cc 1");
        assert_eq!(id(&p, "cc 1"), first);
        assert_ne!(id(&p, "cc 2"), first);
        assert!(Inputs::read("", &p.join("pack"), &p.join("work")).is_err());
        let changed = |name: &str, text: &str| {
            let before = fs::read(p.join(name)).unwrap();
            fs::write(p.join(name), text).unwrap();
            let now = id(&p, "cc 1");
            fs::write(p.join(name), before).unwrap();
            assert_eq!(id(&p, "cc 1"), first);
            now != first
        };
        // Functions this file does not name come and go.
        let funcs = "work/gen/funcs.h";
        assert!(!changed(funcs, "#include \"recomp.h\"\nvoid f0(Ctx *c);\nvoid f1(Ctx *c);\nvoid f2(Ctx *c);\n"));
        // Those it names, whatever else declares or says something about one, and everything else count.
        assert!(changed(funcs, "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f2(Ctx *d);\nvoid f3(Ctx *c);\n"));
        assert!(changed(funcs, "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f3(Ctx *c);\n"));
        assert!(changed(funcs, "void f1(Ctx *c);\n#include \"recomp.h\"\nvoid f2(Ctx *c);\nvoid f3(Ctx *c);\n"));
        assert!(changed(funcs, "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f2(Ctx *c);\nvoid f3(Ctx *c);\n#define f3 f2\n"));
        assert!(changed(funcs, "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f2(Ctx *c);\nvoid f3(Ctx *c);\nint f4(Ctx *c);\n"));
        assert!(changed(funcs, "#include \"recomp.h\"\nvoid f1(Ctx *c);\nvoid f2(Ctx *c);\nstatic\nvoid f3(Ctx *c);\n"));
        assert!(changed("pack/include/recomp.h", "typedef struct Ctx Ctx; \n"));
        assert!(changed("pack/compile.txt", "-O1\n"));
        assert!(changed("work/gen/a.c", "#include \"funcs.h\"\nvoid f1(Ctx *c) { f2(c);  }\n"));
        fs::remove_dir_all(p).unwrap();
    }

    #[test]
    fn only_the_very_object_is_taken() {
        let p = folder("objects");
        let (object, inputs) = (p.join("a.o"), "a".repeat(64));
        fs::write(&object, b"object").unwrap();
        assert!(!valid(&object, &inputs));
        remember(&object, &inputs).unwrap();
        assert!(valid(&object, &inputs));
        assert!(!valid(&object, &"b".repeat(64)));
        fs::write(&object, b"objecT").unwrap();
        assert!(!valid(&object, &inputs));
        fs::write(&object, b"object").unwrap();
        fs::write(p.join("a.id"), &inputs).unwrap();
        assert!(!valid(&object, &inputs));
        remember(&object, &inputs).unwrap();
        fs::rename(&object, p.join("other")).unwrap();
        std::os::unix::fs::symlink(p.join("other"), &object).unwrap();
        assert!(!valid(&object, &inputs));
        forget(&object).unwrap();
        assert!(p.join("other").exists() && !p.join("a.id").exists());
        fs::write(&object, b"object").unwrap();
        remember(&object, &inputs).unwrap();
        fs::create_dir_all(p.join("obj/game")).unwrap();
        for name in ["obj/old.o", "obj/game/other.o", "obj/game/a.o"] { fs::write(p.join(name), b"object").unwrap(); }
        let object = p.join("obj/game/a.o");
        remember(&object, &inputs).unwrap();
        keep_only(&p.join("obj/game"), std::slice::from_ref(&object));
        assert!(valid(&object, &inputs) && !p.join("obj/game/other.o").exists() && !p.join("obj/old.o").exists() && p.join("pack").is_dir());
        fs::remove_dir_all(p).unwrap();
    }
}
