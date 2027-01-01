//! JNI entry called from the isolated Android compiler service. Only the caller
//! thread calls Java; the C compiler may use one or two background workers.
use super::*;
use std::cell::RefCell;
use jni::JNIEnv;
use jni::objects::{JByteArray, JClass, JObject, JString, JValue};
use jni::sys::{jint, jstring};

fn string(env: &mut JNIEnv<'_>, value: &JString<'_>) -> Result<String> {
    env.get_string(value).map(|s| s.to_string_lossy().into_owned()).map_err(|e| Error::Failed(e.to_string()))
}

fn has_compile_progress(env: &mut JNIEnv<'_>, listener: &JObject<'_>) -> Result<bool> {
    let class = env.get_object_class(listener).map_err(|e| Error::Failed(e.to_string()))?;
    if env.get_method_id(&class, "onCompileProgress", "(IIIIJJZ)Z").is_ok() { return Ok(true); }
    // Old app interfaces have no optional method. Don't swallow another
    // pending Java exception (e.g. resource failure).
    if env.exception_check().unwrap_or(true) {
        let error = env.exception_occurred().map_err(|e| Error::Failed(e.to_string()))?;
        env.exception_clear().map_err(|e| Error::Failed(e.to_string()))?;
        if !env.is_instance_of(&error, "java/lang/NoSuchMethodError").map_err(|e| Error::Failed(e.to_string()))? {
            env.throw(error).map_err(|e| Error::Failed(e.to_string()))?;
            return Err(Error::Failed("cannot resolve preparation progress listener".into()));
        }
    }
    Ok(false)
}

#[unsafe(no_mangle)]
pub extern "system" fn Java_io_github_nassct_ierecomp_PhonePreparer_identify3ds(
    env: JNIEnv<'_>, _class: JClass<'_>, fd: jint,
) -> jstring {
    let result = std::panic::catch_unwind(|| {
        let (file, size) = cartridge(fd)?;
        identify(&file, size).map(|e| e.code)
    });
    match result {
        Ok(Ok(code)) => env.new_string(code).map(|s| s.into_raw()).unwrap_or(std::ptr::null_mut()),
        _ => std::ptr::null_mut(),
    }
}

#[unsafe(no_mangle)]
pub extern "system" fn Java_io_github_nassct_ierecomp_PhonePreparer_prepare3ds(
    mut env: JNIEnv<'_>, _class: JClass<'_>, compiler: JString<'_>, pack: JString<'_>, fd: jint,
    work: JString<'_>, kit_sha: JString<'_>, jobs: jint, listener: JObject<'_>, message: JByteArray<'_>,
) -> jint {
    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let work = PathBuf::from(string(&mut env, &work)?);
        let pack = PathBuf::from(string(&mut env, &pack)?);
        let compiler = PhoneCompiler::open(Path::new(&string(&mut env, &compiler)?))?;
        let kit_sha = string(&mut env, &kit_sha)?;
        let has_detail = has_compile_progress(&mut env, &listener)?;
        // Both callbacks run on this one caller thread, never the LLVM workers.
        let shared = RefCell::new(&mut env);
        let mut progress = |step, done| shared.borrow_mut().call_method(&listener, "onProgress", "(II)Z", &[JValue::Int(step), JValue::Int(done as i32)])
            .and_then(|v| v.z()).unwrap_or(false);
        let mut measured = |m: CompileMeasurement| {
            if !has_detail || m.total > i32::MAX as u64 || m.source_bytes_total > i64::MAX as u64 { return true; }
            shared.borrow_mut().call_method(&listener, "onCompileProgress", "(IIIIJJZ)Z",
                &[JValue::Int(m.attempt.into()), JValue::Int(m.completed as i32), JValue::Int(m.total as i32), JValue::Int(m.reused as i32),
                  JValue::Long(m.source_bytes_done as i64), JValue::Long(m.source_bytes_total as i64), JValue::Bool(1)])
                .and_then(|v| v.z()).unwrap_or(false)
        };
        Ok::<_, Error>(finish_result(prepare_measured(&compiler,&pack,fd,&work,&kit_sha,jobs.clamp(1,2) as usize,&mut progress,&mut measured), &work))
    }));
    let (code, said) = match result {
        Ok(Ok(value)) => value,
        Ok(Err(Error::Failed(text))) => (FAILED,text),
        _ => (FAILED,"3DS preparation stopped unexpectedly".into()),
    };
    // A Java listener exception is left pending, like the existing DS JNI API.
    if !env.exception_check().unwrap_or(true) {
        if let Ok(room) = env.get_array_length(&message) {
            if room > 0 {
                let mut n = said.len().min(room as usize - 1);
                while !said.is_char_boundary(n) { n -= 1; }
                let bytes: Vec<i8> = said.as_bytes()[..n].iter().map(|&b| b as i8).chain([0]).collect();
                let _ = env.set_byte_array_region(&message,0,&bytes);
            }
        }
    }
    code
}
