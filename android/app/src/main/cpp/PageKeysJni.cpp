// Whether a page used a key that was pressed in it (#1224). Kotlin:
// works.airos.summit.browser.PageKeysNative.
#include <dlfcn.h>
#include <glib.h>
#include <jni.h>

namespace {

using KeyFunc = void (*)(void* view, guint keyval, gboolean control, gboolean handled, gpointer);
using SetKeyHandler = void (*)(void* view, KeyFunc, gpointer);

SetKeyHandler EngineFunction()
{
    static const auto function = [] {
        // Loaded by wpeview before a page exists.
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        return webkit ? reinterpret_cast<SetKeyHandler>(dlsym(webkit, "webkit_summit_web_view_set_key_handler")) : nullptr;
    }();
    return function;
}

JavaVM* gVM = nullptr;
jclass gBridge = nullptr;
jmethodID gAnswered = nullptr;

// On the main thread, as every call of a web view: one for each key, in the
// order they were pressed.
void Answered(void* view, guint keyval, gboolean control, gboolean handled, gpointer)
{
    JNIEnv* env = nullptr;
    if (!control || gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
        return;
    env->CallStaticVoidMethod(gBridge, gAnswered, reinterpret_cast<jlong>(view), static_cast<jint>(keyval),
        static_cast<jboolean>(handled != FALSE));
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

} // namespace

// False with an engine that does not tell.
extern "C" JNIEXPORT jboolean JNICALL Java_works_airos_summit_browser_PageKeysNative_attach(JNIEnv* env, jclass bridge, jlong view)
{
    if (!view || !EngineFunction())
        return JNI_FALSE;
    if (!gBridge) {
        env->GetJavaVM(&gVM);
        gAnswered = env->GetStaticMethodID(bridge, "answered", "(JIZ)V");
        gBridge = static_cast<jclass>(env->NewGlobalRef(bridge));
    }
    EngineFunction()(reinterpret_cast<void*>(view), Answered, nullptr);
    return JNI_TRUE;
}
