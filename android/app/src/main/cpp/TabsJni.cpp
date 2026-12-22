// The Android app's bridge to the shared rules for tabs (docs/tabs-and-links.md):
// names and icons (#712). Kotlin: works.airos.summit.browser.TabRules.
#include "core/TabOrganizer.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <string>

using nlohmann::json;

namespace {

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value)
        return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string result(chars ? chars : "");
    if (chars)
        env->ReleaseStringUTFChars(value, chars);
    return result;
}

// Through JSON with escapes, so that text outside the BMP (emoji) is modified UTF-8's too.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

} // namespace

#define TABS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_TabRules_##name

// What a typed name and icon become: ["name", "icon"].
TABS_JNI(jstring, cleanLabel)(JNIEnv* env, jclass, jstring name, jstring icon)
{
    return ToJava(env, json::array({summit::CleanTabName(ToString(env, name)), summit::CleanTabIcon(ToString(env, icon))}));
}
