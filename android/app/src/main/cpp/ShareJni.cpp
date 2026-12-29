// Share buttons of websites (#816): navigator.share() from the engine, and
// whether it was shared. Kotlin: works.airos.summit.browser.ShareNative.
#include <dlfcn.h>
#include <glib.h>
#include <jni.h>
#include <linux/memfd.h>
#include <nlohmann/json.hpp>
#include <sys/syscall.h>
#include <unistd.h>

#include <vector>

using nlohmann::json;

namespace {

using ShareFunc = void (*)(void* view, const char* title, const char* text, const char* url, const char* const* names,
    GBytes* const* data, guint count, guint64 request, gpointer);

struct Engine {
    void* (*settings)(void* view) = nullptr;
    void (*enable)(void* settings, gboolean) = nullptr;
    void (*handler)(void* view, ShareFunc, gpointer) = nullptr;
    void (*answer)(guint64 request, gboolean shared) = nullptr;
    Engine()
    {
        // Loaded by wpeview before a page exists.
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        if (!webkit)
            return;
        settings = reinterpret_cast<decltype(settings)>(dlsym(webkit, "webkit_web_view_get_settings"));
        enable = reinterpret_cast<decltype(enable)>(dlsym(webkit, "webkit_summit_settings_set_web_share"));
        handler = reinterpret_cast<decltype(handler)>(dlsym(webkit, "webkit_summit_web_view_set_share_handler"));
        answer = reinterpret_cast<decltype(answer)>(dlsym(webkit, "webkit_summit_answer_share"));
    }
    explicit operator bool() const { return settings && enable && handler && answer; }
};

const Engine& WebKit()
{
    static Engine engine;
    return engine;
}

JavaVM* gVM = nullptr;
jclass gBridge = nullptr;
jmethodID gRequest = nullptr;

// The file in memory: a private page's is not written to storage, and a large
// one does not fill the app's heap. -1 when there is no room.
int InMemory(GBytes* bytes)
{
    gsize size = 0;
    const auto* data = static_cast<const char*>(g_bytes_get_data(bytes, &size));
    const int fd = static_cast<int>(syscall(__NR_memfd_create, "share", MFD_CLOEXEC));
    for (gsize written = 0; fd >= 0 && written < size;) {
        const ssize_t n = TEMP_FAILURE_RETRY(write(fd, data + written, size - written));
        if (n <= 0) {
            close(fd);
            return -1;
        }
        written += n;
    }
    return fd;
}

// On the main thread, as every call of a web view.
void Request(void* view, const char* title, const char* text, const char* url, const char* const* names, GBytes* const* data,
    guint count, guint64 request, gpointer)
{
    JNIEnv* env = nullptr;
    if (gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
        return WebKit().answer(request, FALSE);
    json share {{"title", title ? title : ""}, {"text", text ? text : ""}, {"url", url ? url : ""}, {"names", json::array()}};
    std::vector<jint> files;
    for (guint i = 0; i < count; ++i) {
        const int fd = InMemory(data[i]);
        if (fd < 0) {
            for (const auto open : files)
                close(open);
            return WebKit().answer(request, FALSE);
        }
        share["names"].push_back(names[i] ? names[i] : "");
        files.push_back(fd);
    }
    // ASCII only: NewStringUTF takes modified UTF-8.
    jstring what = env->NewStringUTF(share.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
    jintArray fds = what ? env->NewIntArray(static_cast<jsize>(files.size())) : nullptr;
    if (!fds) {
        env->ExceptionClear();
        for (const auto open : files)
            close(open);
        if (what)
            env->DeleteLocalRef(what);
        return WebKit().answer(request, FALSE);
    }
    env->SetIntArrayRegion(fds, 0, static_cast<jsize>(files.size()), files.data());
    env->CallStaticVoidMethod(gBridge, gRequest, reinterpret_cast<jlong>(view), static_cast<jlong>(request), what, fds);
    env->DeleteLocalRef(fds);
    env->DeleteLocalRef(what);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        WebKit().answer(request, FALSE);
    }
}

} // namespace

#define SHARE_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_ShareNative_##name

// Before the page's first load: a document that exists does not get
// navigator.share() afterwards.
SHARE_JNI(void, attach)(JNIEnv* env, jclass bridge, jlong view)
{
    if (!view || !WebKit())
        return;
    if (!gBridge) {
        env->GetJavaVM(&gVM);
        gRequest = env->GetStaticMethodID(bridge, "request", "(JJLjava/lang/String;[I)V");
        gBridge = static_cast<jclass>(env->NewGlobalRef(bridge));
    }
    auto* page = reinterpret_cast<void*>(view);
    WebKit().enable(WebKit().settings(page), TRUE);
    WebKit().handler(page, Request, nullptr);
}

SHARE_JNI(void, answer)(JNIEnv*, jclass, jlong request, jboolean shared)
{
    if (WebKit())
        WebKit().answer(static_cast<guint64>(request), shared);
}
