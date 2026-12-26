// A page pulled down at its top (#969, src/core/PullToReload.h). Kotlin:
// works.airos.summit.browser.PullToReloadNative.
#include "core/PullToReload.h"

#include <dlfcn.h>
#include <glib.h>
#include <jni.h>

namespace {

using PullFunc = void (*)(void* view, double distance, gboolean ended, gboolean cancelled, gpointer);
using SetPullHandler = void (*)(void* view, PullFunc, gpointer);

SetPullHandler EngineFunction()
{
    static const auto function = [] {
        // Loaded by wpeview before a page exists.
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        return webkit ? reinterpret_cast<SetPullHandler>(dlsym(webkit, "webkit_summit_web_view_set_overscroll_handler")) : nullptr;
    }();
    return function;
}

JavaVM* gVM = nullptr;
jclass gBridge = nullptr;
jmethodID gPulled = nullptr;

// On the main thread, as every call of a web view.
void Pulled(void* view, double distance, gboolean ended, gboolean cancelled, gpointer)
{
    JNIEnv* env = nullptr;
    if (gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
        return;
    env->CallStaticVoidMethod(gBridge, gPulled, reinterpret_cast<jlong>(view), distance,
        static_cast<jboolean>(ended != FALSE), static_cast<jboolean>(cancelled != FALSE));
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

} // namespace

#define SUMMIT_PULL_JNI(type, name) extern "C" JNIEXPORT type JNICALL Java_works_airos_summit_browser_PullToReloadNative_##name

// Nothing to do with an engine that does not tell.
SUMMIT_PULL_JNI(void, attach)(JNIEnv* env, jclass bridge, jlong view, jboolean enabled)
{
    if (!view || !EngineFunction())
        return;
    if (!gBridge) {
        env->GetJavaVM(&gVM);
        gPulled = env->GetStaticMethodID(bridge, "pulled", "(JDZZ)V");
        gBridge = static_cast<jclass>(env->NewGlobalRef(bridge));
    }
    EngineFunction()(reinterpret_cast<void*>(view), enabled ? Pulled : nullptr, nullptr);
}

SUMMIT_PULL_JNI(jboolean, supported)(JNIEnv*, jclass)
{
    return EngineFunction() != nullptr;
}

SUMMIT_PULL_JNI(jboolean, mayPull)(JNIEnv*, jclass, jboolean enabled, jboolean fullScreen, jboolean selectingText, jboolean reloading)
{
    return summit::MayPullToReload({ enabled != JNI_FALSE, fullScreen != JNI_FALSE, selectingText != JNI_FALSE, reloading != JNI_FALSE });
}

SUMMIT_PULL_JNI(jfloat, sign)(JNIEnv*, jclass, jdouble distance)
{
    return static_cast<jfloat>(summit::PullSign(distance));
}

SUMMIT_PULL_JNI(jfloat, rest)(JNIEnv*, jclass)
{
    return static_cast<jfloat>(summit::kPullRest);
}

SUMMIT_PULL_JNI(jboolean, reloads)(JNIEnv*, jclass, jdouble distance)
{
    return summit::PullReloads(distance);
}
