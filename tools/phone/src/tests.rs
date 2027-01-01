use super::*;
use std::sync::atomic::{AtomicUsize, Ordering};

fn temp(name: &str) -> PathBuf {
    static SERIAL: AtomicUsize = AtomicUsize::new(0);
    let p = std::env::temp_dir().join(format!("ie3-phone-{}-{name}-{}", std::process::id(), SERIAL.fetch_add(1,Ordering::Relaxed)));
    fs::create_dir(&p).unwrap();
    p
}

fn put16(b: &mut [u8], at: usize, n: u16) { b[at..at+2].copy_from_slice(&n.to_le_bytes()); }
fn put32(b: &mut [u8], at: usize, n: u32) { b[at..at+4].copy_from_slice(&n.to_le_bytes()); }
fn put64(b: &mut [u8], at: usize, n: u64) { b[at..at+8].copy_from_slice(&n.to_le_bytes()); }

/// Made entirely for this test: an uncompressed four-byte ARM function inside
/// a minimal executable NCCH. No game code, assets, or cartridge data.
fn synthetic_cart() -> Vec<u8> {
    let mut b = vec![0u8;0xa00];
    b[0x100..0x104].copy_from_slice(b"NCCH");
    put64(&mut b,0x118,0x00040000000F7F00);
    b[0x150..0x15a].copy_from_slice(b"CTR-P-AXGP");
    put32(&mut b,0x180,0x400); b[0x18f] = 4;
    put32(&mut b,0x1a0,3); put32(&mut b,0x1a4,2);
    put32(&mut b,0x210,0x100000); put32(&mut b,0x214,1); put32(&mut b,0x218,4);
    b[0x600..0x605].copy_from_slice(b".code"); put32(&mut b,0x60c,4);
    put32(&mut b,0x800,0xE12FFF1E); // bx lr
    b
}

fn pack(p: &Path) {
    fs::create_dir(p).unwrap();
    fs::write(p.join("compile.txt"),"-I{gen}\n").unwrap();
    fs::write(p.join("link.txt"),"-o\n{out}\n@{objects}\n").unwrap();
    fs::write(p.join("module.c"),"void sample(void) {}\n").unwrap();
    fs::write(p.join("arm_ops.c"),"void sample2(void) {}\n").unwrap();
    let about = serde_json::json!({"format_version":1,"abi_version":3,"host_only":true,"engine_version":"0.1.0","sdl_version":"3.4.18","abi":"arm64-v8a","module_id":"ie3ogre","game_id":"ie3_eur","game_code":"AXGP","region":"EU","languages":["en","fr","de"],"title":"Synthetic","subtitle":"","library":LIBRARY,"library_sha256":"{library_sha256}","pak":"","pak_sha256":"","achievements":"","signer_fingerprint":"","signature":"","engine":"3ds","cartridge_sha256":"{cartridge_sha256}"});
    fs::write(p.join("module-ie3ogre.json"),serde_json::to_string(&about).unwrap()).unwrap();
}

/// A tiny structural ELF fixture, used only to exercise module publication and
/// cancellation without a toolchain or an actual cartridge.
fn synthetic_elf() -> Vec<u8> {
    let mut b = vec![0u8;576];
    b[..6].copy_from_slice(b"\x7fELF\x02\x01"); put16(&mut b,16,3); put16(&mut b,18,183);
    put64(&mut b,32,64); put64(&mut b,40,128); put16(&mut b,54,56); put16(&mut b,56,1);
    put16(&mut b,58,64); put16(&mut b,60,3);
    put32(&mut b,64,1); put64(&mut b,112,16384);
    put32(&mut b,192+4,3); put64(&mut b,192+24,384); put64(&mut b,192+32,18);
    b[384..402].copy_from_slice(b"\0clockwork_module\0");
    put32(&mut b,256+4,11); put64(&mut b,256+24,448); put64(&mut b,256+32,24);
    put32(&mut b,256+40,1); put64(&mut b,256+56,24);
    put32(&mut b,448,1); b[452]=0x12; put16(&mut b,454,1);
    b
}

struct FakeCompiler { calls: AtomicUsize }
impl Compiler for FakeCompiler {
    fn id(&self)->Result<String> { Ok("fake 1".into()) }
    fn compile(&self,args:&[String])->Result<()> {
        self.calls.fetch_add(1,Ordering::Relaxed);
        let mut b = synthetic_elf(); put16(&mut b,16,1);
        fs::write(args.last().unwrap(),b)?;
        Ok(())
    }
    fn link(&self,args:&[String])->Result<()> {
        let at=args.iter().position(|a|a=="-o").unwrap();
        fs::write(&args[at+1],synthetic_elf())?;
        Ok(())
    }
}

#[test]
fn exact_edition_and_elf_validation() {
    assert!(edition(0x00040000000F7F00,"CTR-P-AXGP").is_some());
    assert!(edition(0x00040000000F7F00,"CTR-P-AXGZ").is_none());
    assert!(edition(0,"CTR-P-AXGP").is_none());
    let mut b=synthetic_elf(); assert!(validate_elf(&b).is_ok());
    put64(&mut b,112,4096); assert!(validate_elf(&b).is_err());
    put64(&mut b,112,16384); b[385]=b'X'; assert!(validate_elf(&b).is_err());
}

#[test]
fn preparation_cancels_then_resumes_without_copying_cart() {
    let root=temp("resume"); let pack_path=root.join("pack"); pack(&pack_path);
    let cart=root.join("synthetic.cxi"); let bytes=synthetic_cart(); fs::write(&cart,&bytes).unwrap();
    let file=File::open(&cart).unwrap(); let work=root.join("work"); let hash="a".repeat(64);
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    let result=prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |step,_| step != STEP_COMPILE);
    assert!(matches!(result,Err(Error::Stopped)));
    assert!(work.join("translation.done").is_file());
    let previous=cc.calls.load(Ordering::Relaxed);
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    let module=work.join("module-ie3ogre");
    let names:Vec<_>=fs::read_dir(&module).unwrap().map(|e|e.unwrap().file_name()).collect();
    assert_eq!(names.len(),2);
    assert!(module.join(LIBRARY).is_file());
    let m:serde_json::Value=serde_json::from_slice(&fs::read(module.join("module.json")).unwrap()).unwrap();
    assert_eq!(m["cartridge_sha256"],hex(Sha256::digest(&bytes)));
    assert_eq!(m["library_sha256"],sha_file(&module.join(LIBRARY)).unwrap());
    assert!(!work.join("extracted").exists());
    assert!(!work.join("gen").exists());
    assert!(work.join("obj/ie3ogre").is_dir());
    assert!(cc.calls.load(Ordering::Relaxed)>=previous);
    let count=cc.calls.load(Ordering::Relaxed);
    // Simulate process death after the ready directory was atomically committed
    // but before its private generated scratch was removed.
    fs::create_dir(work.join("gen")).unwrap();
    fs::write(work.join("gen/stale.c"),b"void stale(void) {}\n").unwrap();
    fs::write(work.join("stamp"),format!("{FORMAT}\n{hash}\nAXGP\n{}\n",hex(Sha256::digest(&bytes)))).unwrap();
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    assert_eq!(cc.calls.load(Ordering::Relaxed),count,"pending module is reused");
    assert!(!work.join("gen").exists());
    assert!(module.join(LIBRARY).is_file());
    fs::create_dir(work.join("gen")).unwrap();
    fs::write(work.join("gen/other-edition.c"),b"void other(void) {}\n").unwrap();
    fs::write(work.join("stamp"),"different cartridge/kit").unwrap();
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    assert!(work.join("gen/other-edition.c").exists(),"keep another preparation's scratch");
    let descriptor=pack_path.join("module-ie3ogre.json");
    let mut changed:serde_json::Value=serde_json::from_str(&fs::read_to_string(&descriptor).unwrap()).unwrap();
    changed["engine_version"]=serde_json::json!("0.2.0");
    fs::write(&descriptor,serde_json::to_string(&changed).unwrap()).unwrap();
    assert!(matches!(prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true),Err(Error::Failed(_))));
    assert_eq!(fs::read(cart).unwrap(),bytes);
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn corrupt_generated_ready_is_retained_and_explicit_retry_prepares_new_result() {
    let root=temp("ready-recovery"); let pack_path=root.join("pack"); pack(&pack_path);
    let cart=root.join("synthetic.cxi"); let bytes=synthetic_cart(); fs::write(&cart,&bytes).unwrap();
    let file=File::open(&cart).unwrap(); let work=root.join("work"); let hash="a".repeat(64);
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    let pending=work.join("module-ie3ogre");
    let original=fs::read(pending.join(LIBRARY)).unwrap();
    let old_inode=std::os::unix::fs::MetadataExt::ino(&fs::metadata(&pending).unwrap());
    fs::write(pending.join("module.json"),b"broken generated manifest").unwrap();
    let before=cc.calls.load(Ordering::Relaxed);
    // These are synthetic user-side fixtures *outside* compiler work.
    let installed=root.join("installed"); let saves=root.join("saves");
    fs::create_dir(&installed).unwrap(); fs::create_dir(&saves).unwrap();
    fs::write(installed.join("module"),b"old installed module").unwrap();
    fs::write(saves.join("save"),b"old save").unwrap();
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    assert_eq!(cc.calls.load(Ordering::Relaxed),before,"its objects are good: linked again");
    let entries=fs::read_dir(work.join("rejected-ready/ie3ogre")).unwrap().collect::<io::Result<Vec<_>>>().unwrap();
    assert_eq!(entries.len(),1);
    let rejected=entries[0].path();
    assert_eq!(std::os::unix::fs::MetadataExt::ino(&fs::metadata(&rejected).unwrap()),old_inode);
    assert_eq!(fs::read(rejected.join("module.json")).unwrap(),b"broken generated manifest");
    assert_eq!(fs::read(rejected.join(LIBRARY)).unwrap(),original);
    assert!(validate_module(&pending.join(LIBRARY)).is_ok());
    assert_eq!(fs::read(installed.join("module")).unwrap(),b"old installed module");
    assert_eq!(fs::read(saves.join("save")).unwrap(),b"old save");
    assert_eq!(fs::read(cart).unwrap(),bytes);
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn nonseekable_document_is_rejected() {
    let mut fds=[-1;2];
    assert_eq!(unsafe{libc::pipe(fds.as_mut_ptr())},0);
    let file=unsafe{File::from_raw_fd(fds[0])}; let _writer=unsafe{File::from_raw_fd(fds[1])};
    assert!(matches!(cartridge(file.as_raw_fd()),Err(Error::LocalFileRequired)));
}

#[test]
fn interrupted_object_never_becomes_a_cache_hit() {
    struct Interrupted;
    impl Compiler for Interrupted {
        fn id(&self)->Result<String> { Ok("fake 1".into()) }
        fn compile(&self,args:&[String])->Result<()> {
            let mut b=synthetic_elf(); put16(&mut b,16,1);
            fs::write(args.last().unwrap(),&b[..20])?; // valid ELF header, otherwise incomplete
            Err(Error::Stopped)
        }
        fn link(&self,_:&[String])->Result<()> { panic!("interrupted objects must never reach link") }
    }
    let root=temp("partial-object"); let pack_path=root.join("pack"); pack(&pack_path);
    let cart=root.join("synthetic.cxi"); fs::write(&cart,synthetic_cart()).unwrap();
    let file=File::open(&cart).unwrap(); let work=root.join("work"); let hash="a".repeat(64);
    assert!(matches!(prepare(&Interrupted,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true),Err(Error::Stopped)));
    let names:Vec<_>=fs::read_dir(work.join("obj/ie3ogre")).unwrap().map(|e|e.unwrap().file_name().to_string_lossy().into_owned()).collect();
    assert!(!names.is_empty()); assert!(names.iter().all(|n|n.ends_with(".o.part")));
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    prepare(&cc,&pack_path,file.as_raw_fd(),&work,&hash,1,&mut |_,_|true).unwrap();
    assert!(cc.calls.load(Ordering::Relaxed)>0);
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn measured_compile_units_bytes_and_verified_cache() {
    let root=temp("measured");
    let pack_path=root.join("pack"); pack(&pack_path);
    let work=root.join("work");
    fs::create_dir_all(work.join("gen")).unwrap();
    fs::write(work.join("gen/one.c"), b"void one(void) {}").unwrap();
    fs::write(work.join("gen/two.c"), b"void two(void) {}\n").unwrap();
    let expected = 4;
    let bytes = source_files(&pack_path,&work).unwrap().iter().map(|p| p.metadata().unwrap().len()).sum();
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    let mut measurements=Vec::new();
    compile_files(&cc,&pack_path,&work,&work.join("obj/ie3ogre"),2,1,&mut |_,_|true,&mut |m| { measurements.push(m); true }).unwrap();
    assert_eq!(measurements[0], CompileMeasurement::new(expected,bytes));
    assert_eq!(measurements.last().unwrap().completed,expected);
    assert_eq!(measurements.last().unwrap().source_bytes_done,bytes);
    assert_eq!(measurements.last().unwrap().reused,0);
    assert!(measurements.windows(2).all(|p| p[0].completed<=p[1].completed && p[0].source_bytes_done<=p[1].source_bytes_done));
    assert_eq!(cc.calls.load(Ordering::Relaxed),expected as usize);
    let mut reuse=Vec::new();
    compile_files(&cc,&pack_path,&work,&work.join("obj/ie3ogre"),1,1,&mut |_,_|true,&mut |m| { reuse.push(m); true }).unwrap();
    assert_eq!(reuse.last().unwrap().completed,expected);
    assert_eq!(reuse.last().unwrap().reused,expected);
    assert_eq!(reuse.last().unwrap().source_bytes_done,bytes);
    assert_eq!(cc.calls.load(Ordering::Relaxed),expected as usize);
    fs::remove_dir_all(root).unwrap();
}

#[test]
fn measured_cancellation_before_workers_and_failure_never_count_done() {
    let root=temp("measure-cancel");
    let pack_path=root.join("pack"); pack(&pack_path);
    let work=root.join("work");
    fs::create_dir_all(work.join("gen")).unwrap();
    fs::write(work.join("gen/start.c"), b"void start(void) {}").unwrap();
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    let mut observed=Vec::new();
    let result=compile_files(&cc,&pack_path,&work,&work.join("obj/ie3ogre"),1,1,&mut |_,_|true,&mut |m| { observed.push(m); false });
    assert!(matches!(result,Err(Error::Stopped)));
    assert_eq!(observed.len(),1);
    assert_eq!(observed[0].completed,0);
    assert_eq!(cc.calls.load(Ordering::Relaxed),0);
    struct FailingCompiler;
    impl Compiler for FailingCompiler {
        fn id(&self)->Result<String> { Ok("fake 1".into()) }
        fn compile(&self,_:&[String])->Result<()> { Err(Error::Failed("synthetic compile failure".into())) }
        fn link(&self,_:&[String])->Result<()> { panic!("failed compile must not link") }
    }
    let mut failed=Vec::new();
    let result=compile_files(&FailingCompiler,&pack_path,&work,&work.join("obj/ie3ogre"),1,1,&mut |_,_|true,&mut |m| { failed.push(m); true });
    assert!(matches!(result,Err(Error::Failed(_))));
    assert!(failed.iter().all(|m| m.completed==0 && m.source_bytes_done==0));
    fs::remove_dir_all(root).unwrap();
}

/// The app is updated: another kit, the same compiler. Only what changed is compiled.
#[test]
fn a_new_kit_takes_the_objects_of_the_one_before() {
    struct Named<'a>(&'a FakeCompiler, &'a str);
    impl Compiler for Named<'_> {
        fn id(&self)->Result<String> { Ok(self.1.into()) }
        fn compile(&self,args:&[String])->Result<()> { self.0.compile(args) }
        fn link(&self,args:&[String])->Result<()> { self.0.link(args) }
    }
    let root=temp("new-kit"); let pack_path=root.join("pack"); pack(&pack_path);
    let cart=root.join("synthetic.cxi"); fs::write(&cart,synthetic_cart()).unwrap();
    let file=File::open(&cart).unwrap(); let work=root.join("work");
    let cc=FakeCompiler{calls:AtomicUsize::new(0)};
    let compiled=|compiler:&str,kit:&str| {
        let before=cc.calls.load(Ordering::Relaxed);
        prepare(&Named(&cc,compiler),&pack_path,file.as_raw_fd(),&work,&kit.repeat(64),1,&mut |_,_|true).unwrap();
        fs::remove_dir_all(work.join("module-ie3ogre")).unwrap(); // the app took it
        cc.calls.load(Ordering::Relaxed)-before
    };
    let whole=compiled("cc 1","a");
    assert!(whole>2);
    fs::write(work.join("obj/ie3ogre/gone.o"),b"of C that is no longer made").unwrap();
    assert_eq!(compiled("cc 1","b"),0);
    assert!(!work.join("obj/ie3ogre/gone.o").exists());
    fs::write(pack_path.join("arm_ops.c"),"void sample3(void) {}\n").unwrap();
    assert_eq!(compiled("cc 1","c"),1);
    // A bit turned over on the disk, in a file that still looks like an object.
    let object=work.join("obj/ie3ogre/module.o");
    let mut bytes=fs::read(&object).unwrap(); *bytes.last_mut().unwrap()^=1; fs::write(&object,bytes).unwrap();
    assert_eq!(compiled("cc 1","c"),1);
    assert_eq!(compiled("cc 2","c"),whole);
    fs::write(pack_path.join("compile.txt"),"-I{gen}\n-O1\n").unwrap();
    assert_eq!(compiled("cc 2","c"),whole);
    fs::remove_dir_all(root).unwrap();
}

/// An object of the kit before that does not fit, though it is whole: once, everything is compiled again.
#[test]
fn a_link_that_fails_with_kept_objects_compiles_them_again() {
    struct Fussy { cc: FakeCompiler, refuse: AtomicUsize }
    impl Compiler for Fussy {
        fn id(&self)->Result<String> { self.cc.id() }
        fn compile(&self,args:&[String])->Result<()> { self.cc.compile(args) }
        fn link(&self,args:&[String])->Result<()> {
            if self.refuse.load(Ordering::Relaxed)>0 {
                self.refuse.fetch_sub(1,Ordering::Relaxed); return Err(Error::Failed("link".into())); }
            self.cc.link(args)
        }
    }
    let root=temp("relink"); let pack_path=root.join("pack"); pack(&pack_path);
    let cart=root.join("synthetic.cxi"); fs::write(&cart,synthetic_cart()).unwrap();
    let file=File::open(&cart).unwrap(); let work=root.join("work");
    let cc=Fussy{cc:FakeCompiler{calls:AtomicUsize::new(0)},refuse:AtomicUsize::new(1)};
    let run=|kit:&str| {
        let mut seen=Vec::new();
        let before=cc.cc.calls.load(Ordering::Relaxed);
        let result=prepare_measured(&cc,&pack_path,file.as_raw_fd(),&work,&kit.repeat(64),1,&mut |_,_|true,&mut |m| { seen.push(m); true });
        let _=fs::remove_dir_all(work.join("module-ie3ogre"));
        (result,cc.cc.calls.load(Ordering::Relaxed)-before,seen.last().unwrap().attempt)
    };
    // Nothing was kept: the kit is what does not link.
    let (result,whole,attempt)=run("a"); assert!(result.is_err() && whole>0 && attempt==1);
    let (result,again,_)=run("a"); assert!(result.is_ok()); assert_eq!(again,whole);
    cc.refuse.store(1,Ordering::Relaxed);
    let (result,again,attempt)=run("b"); assert!(result.is_ok()); assert_eq!((again,attempt),(whole,2));
    cc.refuse.store(2,Ordering::Relaxed);
    assert!(run("c").0.is_err());
    fs::remove_dir_all(root).unwrap();
}
