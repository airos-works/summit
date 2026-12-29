// The Android app's bridge to a tab's back/forward list (#829), as
// linux/common/Browser.cpp's. Kotlin: works.airos.summit.browser.PageHistoryNative.
#include <dlfcn.h>
#include <jni.h>
#include <nlohmann/json.hpp>

using nlohmann::json;

namespace {

struct Engine {
    void* (*list)(void* view) = nullptr;
    void* (*nth)(void* list, int offset) = nullptr;
    const char* (*title)(void* item) = nullptr;
    const char* (*address)(void* item) = nullptr;
    void (*go)(void* view, void* item) = nullptr;
};

// Functions of the engine, loaded (by wpeview) before a page exists; the last one is null without them.
const Engine& engine()
{
    static const Engine found = [] {
        Engine e;
        void* webkit = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        if (!webkit)
            return e;
        e.list = reinterpret_cast<decltype(e.list)>(dlsym(webkit, "webkit_web_view_get_back_forward_list"));
        e.nth = reinterpret_cast<decltype(e.nth)>(dlsym(webkit, "webkit_back_forward_list_get_nth_item"));
        e.title = reinterpret_cast<decltype(e.title)>(dlsym(webkit, "webkit_back_forward_list_item_get_title"));
        e.address = reinterpret_cast<decltype(e.address)>(dlsym(webkit, "webkit_back_forward_list_item_get_uri"));
        if (e.list && e.nth && e.title && e.address)
            e.go = reinterpret_cast<decltype(e.go)>(dlsym(webkit, "webkit_web_view_go_to_back_forward_list_item"));
        return e;
    }();
    return found;
}

} // namespace

// The pages before this one, or after it, the nearest first: [{"title", "url"}].
extern "C" JNIEXPORT jstring JNICALL Java_works_airos_summit_browser_PageHistoryNative_pages(JNIEnv* env, jclass, jlong view, jboolean forward)
{
    json pages = json::array();
    if (const auto& e = engine(); view && e.go) {
        void* list = e.list(reinterpret_cast<void*>(view));
        const int step = forward ? 1 : -1;
        for (int offset = step; void* item = e.nth(list, offset); offset += step) {
            const char* title = e.title(item);
            const char* address = e.address(item);
            pages.push_back({{"title", title ? title : ""}, {"url", address ? address : ""}});
        }
    }
    return env->NewStringUTF(pages.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// Goes to the page that many steps on, or back (less than 0), if the list still has it there.
extern "C" JNIEXPORT void JNICALL Java_works_airos_summit_browser_PageHistoryNative_go(JNIEnv*, jclass, jlong view, jint offset)
{
    const auto& e = engine();
    if (!view || !e.go || !offset)
        return;
    if (void* item = e.nth(e.list(reinterpret_cast<void*>(view)), offset))
        e.go(reinterpret_cast<void*>(view), item);
}
