// Optional Android system haptic feedback for accepted virtual controls.
// No raw vibrator access: the hosting Activity respects the user's settings.
#pragma once
#include <cstdint>

#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <jni.h>
#endif

namespace android_haptic {

struct Limiter {
    bool seen = false;
    uint64_t last = 0;
    bool allow(bool enabled, uint64_t now) {
        if (!enabled) return false;
        if (seen && now >= last && now - last < 50) return false;
        seen = true;
        last = now;
        return true;
    }
};

#ifdef __ANDROID__
// The Activity class lives for the process. Older APKs lack this optional
// method; clear that lookup exception and quietly report it unavailable.
inline jmethodID method(JNIEnv *env, jobject activity) {
    static bool resolved = false;
    static jmethodID call = nullptr;
    if (resolved) return call;
    jclass cls = env->GetObjectClass(activity);
    if (!cls) {
        if (env->ExceptionCheck()) env->ExceptionClear();
        return nullptr;
    }
    call = env->GetMethodID(cls, "touchControlHaptic", "()V");
    if (env->ExceptionCheck()) { env->ExceptionClear(); call = nullptr; }
    env->DeleteLocalRef(cls);
    resolved = true;
    return call;
}
inline bool available() {
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    if (!env) return false;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!activity) return false;
    bool ok = method(env, activity) != nullptr;
    env->DeleteLocalRef(activity);
    return ok;
}
inline void press(bool enabled, uint64_t now) {
    static Limiter limiter;
    if (!limiter.allow(enabled, now)) return;
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    if (!env) return;
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!activity) return;
    if (const auto call = method(env, activity)) {
        env->CallVoidMethod(activity, call);
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    env->DeleteLocalRef(activity);
}
#else
inline bool available() { return false; }
inline void press(bool, uint64_t) {}
#endif

} // namespace android_haptic
