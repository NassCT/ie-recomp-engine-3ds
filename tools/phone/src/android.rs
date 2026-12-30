//! JNI entry called from the isolated Android compiler service. Only the caller
//! thread calls Java; the C compiler may use one or two background workers.
use super::*;
use jni::JNIEnv;
use jni::objects::{JByteArray, JClass, JObject, JString, JValue};
use jni::sys::{jint, jstring};

fn string(env: &mut JNIEnv<'_>, value: &JString<'_>) -> Result<String> {
    env.get_string(value).map(|s| s.to_string_lossy().into_owned()).map_err(|e| Error::Failed(e.to_string()))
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
        let mut progress = |step, done| env.call_method(&listener, "onProgress", "(II)Z", &[JValue::Int(step), JValue::Int(done as i32)])
            .and_then(|v| v.z()).unwrap_or(false);
        Ok::<_, Error>(finish_result(prepare(&compiler,&pack,fd,&work,&kit_sha,jobs.clamp(1,2) as usize,&mut progress), &work))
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
