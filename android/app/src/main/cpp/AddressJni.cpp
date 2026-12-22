// The Android app's address field besides pages: browser commands, the
// calculator and quick create (#631, #723; core/Commands.h). Kotlin:
// works.airos.summit.browser.AddressNative.
#include "core/Commands.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

using nlohmann::json;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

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

// ASCII only: NewStringUTF takes modified UTF-8.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

} // namespace

#define ADDRESS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_AddressNative_##name

// [{"id", "title", "url", "preferred"}]: id is a command's, "=" for the
// calculator's result (url) or "" for a page to open (url). supported is a
// JSON list of ids.
ADDRESS_JNI(jstring, commands)(JNIEnv* env, jclass, jstring typed, jstring supported, jboolean page, jboolean privateTab, jboolean tor)
{
    const auto list = json::parse(ToString(env, supported), nullptr, false);
    const auto ids = list.is_array() ? list.get<std::vector<std::string>>() : std::vector<std::string>();
    json rows = json::array();
    std::lock_guard lock(gLock);
    // What was chosen before is not used in a private tab, as history is not.
    static const summit::commands::Picks none;
    for (const auto& row : summit::commands::Suggest(ToString(env, typed), { static_cast<bool>(page), static_cast<bool>(privateTab), static_cast<bool>(tor) },
             privateTab || tor ? none : gProfile.commandPicks, std::time(nullptr), 3,
             [&](std::string_view id) { return std::find(ids.begin(), ids.end(), id) != ids.end(); }))
        rows.push_back({ { "id", row.kind == summit::Suggestion::Kind::Calculator ? "=" : row.command }, { "title", row.title }, { "url", row.url },
            { "preferred", row.preferred } });
    return ToJava(env, rows);
}

ADDRESS_JNI(void, commandPicked)(JNIEnv* env, jclass, jstring typed, jstring id)
{
    std::lock_guard lock(gLock);
    summit::commands::RecordPick(gProfile.commandPicks, ToString(env, typed), ToString(env, id), std::time(nullptr));
}
