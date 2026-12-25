// Printing (#940): the engine lays a page or frame out for the paper and
// draws it into a PDF; window.print(). Kotlin: works.airos.summit.browser.PrintNative.
#include <dlfcn.h>
#include <glib.h>
#include <jni.h>
#include <unistd.h>


namespace {

struct Engine {
    void (*toPDF)(void* view, guint64 frame, double width, double height, double top, double right, double bottom, double left,
        gboolean backgrounds, void (*)(GBytes*, guint, gpointer), gpointer) = nullptr;
    void (*handler)(void (*)(void* view, guint64 frame, gpointer), gpointer) = nullptr;
    Engine()
    {
        // Loaded by wpeview before a page exists.
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        if (!webkit)
            return;
        toPDF = reinterpret_cast<decltype(toPDF)>(dlsym(webkit, "webkit_summit_web_view_print_to_pdf"));
        handler = reinterpret_cast<decltype(handler)>(dlsym(webkit, "webkit_summit_set_print_handler"));
    }
    explicit operator bool() const { return toPDF && handler; }
};

const Engine& WebKit()
{
    static Engine engine;
    return engine;
}

JavaVM* gVM = nullptr;
jclass gBridge = nullptr;
jmethodID gAsked = nullptr, gDrawn = nullptr;

template<typename... Arguments>
void Call(jmethodID method, Arguments... arguments)
{
    JNIEnv* env = nullptr;
    if (gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
        return;
    env->CallStaticVoidMethod(gBridge, method, arguments...);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

} // namespace

#define PRINT_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PrintNative_##name

// False with an engine that cannot print. The calls come on the main thread.
PRINT_JNI(jboolean, attach)(JNIEnv* env, jclass bridge)
{
    if (!WebKit())
        return JNI_FALSE;
    if (gBridge)
        return JNI_TRUE;
    env->GetJavaVM(&gVM);
    gAsked = env->GetStaticMethodID(bridge, "asked", "(JJ)V");
    gDrawn = env->GetStaticMethodID(bridge, "drawn", "(JJI)V");
    gBridge = static_cast<jclass>(env->NewGlobalRef(bridge));
    WebKit().handler([](void* view, guint64 frame, gpointer) {
        Call(gAsked, reinterpret_cast<jlong>(view), static_cast<jlong>(frame));
    }, nullptr);
    return JNI_TRUE;
}

// Paper and margins in points. The document goes to drawn(), for free().
PRINT_JNI(void, draw)(JNIEnv*, jclass, jlong view, jlong frame, jlong request, jdouble width, jdouble height, jdouble top, jdouble right,
    jdouble bottom, jdouble left)
{
    WebKit().toPDF(reinterpret_cast<void*>(view), static_cast<guint64>(frame), width, height, top, right, bottom, left, FALSE,
        [](GBytes* pdf, guint pages, gpointer data) {
            auto* request = static_cast<jlong*>(data);
            Call(gDrawn, *request, reinterpret_cast<jlong>(pdf && pages ? g_bytes_ref(pdf) : nullptr), static_cast<jint>(pages));
            delete request;
        }, new jlong(request));
}

// The document into fd, which it closes; on any thread.
PRINT_JNI(jboolean, write)(JNIEnv*, jclass, jlong document, jint fd)
{
    gsize size = 0;
    const auto* data = static_cast<const char*>(g_bytes_get_data(reinterpret_cast<GBytes*>(document), &size));
    gsize written = 0;
    while (written < size) {
        const ssize_t n = TEMP_FAILURE_RETRY(::write(fd, data + written, size - written));
        if (n <= 0)
            break;
        written += n;
    }
    close(fd);
    return written == size;
}

PRINT_JNI(jlong, keep)(JNIEnv*, jclass, jlong document)
{
    return reinterpret_cast<jlong>(g_bytes_ref(reinterpret_cast<GBytes*>(document)));
}

PRINT_JNI(void, free)(JNIEnv*, jclass, jlong document)
{
    g_bytes_unref(reinterpret_cast<GBytes*>(document));
}
