// Notify me when this page changes (#1376): core/PageWatch.h for PageWatch.kt.
#include "core/PageWatch.h"
#include "core/Profile.h"
#include "core/SpaceLock.h"
#include <jni.h>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>

extern std::mutex gLock;
extern summit::Profile gProfile;

namespace summit::android {
std::shared_ptr<sincelastvisit::Store> SinceLastVisitStore();
}

namespace {
using json = nlohmann::json;
using namespace summit::pagewatch;

std::mutex gWatchLock;
std::shared_ptr<summit::sincelastvisit::Store> gPages;
std::shared_ptr<Watches> gWatches;
// Being checked now, by key.
std::map<std::string, Watch> gTaken;

// The profile's, whose pages are read by then: call it on a worker.
std::shared_ptr<Watches> Get()
{
    auto pages = summit::android::SinceLastVisitStore();
    if (!pages) return nullptr;
    std::lock_guard lock(gWatchLock);
    if (pages != gPages) {
        gWatches = std::shared_ptr<Watches>(new Watches(*pages), [pages](Watches* watches) { delete watches; });
        gPages = pages;
        gTaken.clear();
    }
    return gWatches;
}

std::string ToString(JNIEnv* env, jstring value)
{
    if (!value) return {};
    const char* chars = env->GetStringUTFChars(value, nullptr);
    std::string text = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(value, chars);
    return text;
}

// ASCII only, so that NewStringUTF takes it.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// {"kind": 0 to 3, "words", "amount": as typed}. Nothing for an amount that is none.
std::optional<Condition> ReadCondition(const std::string& text)
{
    const auto item = json::parse(text, nullptr, false);
    if (!item.is_object()) return std::nullopt;
    Condition condition;
    condition.kind = Kind(std::clamp(item.value("kind", 0), 0, 3));
    condition.words = item.value("words", "");
    if (condition.kind == Kind::Below) {
        const auto amount = ParseAmount(item.value("amount", ""));
        if (!amount || !(*amount > 0)) return std::nullopt;
        condition.amount = *amount;
    }
    return condition;
}

summit::SinceLastVisitPreferences Preferences()
{
    std::lock_guard lock(gLock);
    return gProfile.sinceLastVisit;
}

json Row(const Watch& watch)
{
    return { { "key", watch.key }, { "address", watch.Address() }, { "container", watch.container }, { "space", watch.space },
        { "hours", watch.hours }, { "kind", int(watch.condition.kind) }, { "words", watch.condition.words }, { "amount", watch.condition.amount },
        { "often", HoursLabel(watch.hours) }, { "when", ConditionLabel(watch.condition) }, { "checked", watch.checked }, { "result", ResultText(watch) } };
}
} // namespace

#define SUMMIT_WATCH_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_PageWatchNative_##name

SUMMIT_WATCH_JNI(jboolean, canWatch)(JNIEnv* env, jclass, jstring url, jboolean unrecorded)
{
    return CanWatch(Preferences(), ToString(env, url), unrecorded);
}

// Empty: the amount is none.
SUMMIT_WATCH_JNI(jstring, script)(JNIEnv* env, jclass, jstring condition)
{
    const auto wanted = ReadCondition(ToString(env, condition));
    return env->NewStringUTF(wanted ? WatchScript(*wanted).c_str() : "");
}

// "yes", "already", "noPrice" or "no".
SUMMIT_WATCH_JNI(jstring, start)(JNIEnv* env, jclass, jstring url, jint container, jstring space, jint hours, jstring condition, jstring value,
    jboolean unrecorded, jlong now)
{
    const auto wanted = ReadCondition(ToString(env, condition));
    const auto watches = Get();
    auto started = Started::No;
    if (watches && wanted)
        started = watches->Start(Preferences(), ToString(env, url), uint32_t(container), ToString(env, space), hours, *wanted, ToString(env, value), now, unrecorded);
    return env->NewStringUTF(started == Started::Yes ? "yes" : started == Started::AlreadySo ? "already" : started == Started::NoPrice ? "noPrice" : "no");
}

SUMMIT_WATCH_JNI(void, stop)(JNIEnv* env, jclass, jstring key)
{
    if (const auto watches = Get()) watches->Stop(ToString(env, key));
}

// The watch of a page, or {}.
SUMMIT_WATCH_JNI(jstring, find)(JNIEnv* env, jclass, jstring url, jint container)
{
    const auto watches = Get();
    const auto watch = watches ? watches->Find(ToString(env, url), uint32_t(container)) : std::nullopt;
    return ToJava(env, watch ? Row(*watch) : json::object());
}

// {"watches": those that may be shown, "hidden": how many are in locked spaces}.
SUMMIT_WATCH_JNI(jstring, list)(JNIEnv* env, jclass)
{
    json rows = json::array();
    int hidden = 0;
    if (const auto watches = Get()) {
        const auto all = watches->List();
        std::lock_guard lock(gLock);
        for (const auto& watch : all) {
            if (MayShow(gProfile, watch)) rows.push_back(Row(watch));
            else ++hidden;
        }
    }
    return ToJava(env, { { "watches", rows }, { "hidden", hidden } });
}

// Of a watch, whether its space is locked or not.
SUMMIT_WATCH_JNI(jstring, space)(JNIEnv* env, jclass, jstring key)
{
    const auto name = ToString(env, key);
    if (const auto watches = Get())
        for (const auto& watch : watches->List())
            if (watch.key == name) return env->NewStringUTF(watch.space.c_str());
    return env->NewStringUTF("");
}

SUMMIT_WATCH_JNI(jlong, nextDue)(JNIEnv*, jclass)
{
    const auto watches = Get();
    return watches ? watches->NextDue() : 0;
}

// The next page to check, now this process's: {"key", "address", "container", "script"}, or {}.
SUMMIT_WATCH_JNI(jstring, take)(JNIEnv* env, jclass, jlong now, jboolean metered, jboolean saving)
{
    const auto watches = Get();
    if (!watches) return ToJava(env, json::object());
    const auto preferences = Preferences();
    Around around { preferences };
    around.metered = metered;
    around.saving = saving;
    const auto watch = watches->Take(now, around);
    if (!watch) return ToJava(env, json::object());
    {
        std::lock_guard lock(gWatchLock);
        gTaken[watch->key] = *watch;
    }
    return ToJava(env, { { "key", watch->key }, { "address", watch->Address() }, { "container", watch->container }, { "script", WatchScript(watch->condition) } });
}

namespace {
std::optional<Watch> Taken(const std::string& key)
{
    std::lock_guard lock(gWatchLock);
    auto found = gTaken.extract(key);
    return found ? std::optional(std::move(found.mapped())) : std::nullopt;
}
}

SUMMIT_WATCH_JNI(void, interrupted)(JNIEnv* env, jclass, jstring key)
{
    const auto watches = Get();
    const auto watch = Taken(ToString(env, key));
    if (watches && watch) watches->Interrupted(*watch);
}

// What to tell, {"title", "body", "locked"}, or {}.
SUMMIT_WATCH_JNI(jstring, finish)(JNIEnv* env, jclass, jstring key, jboolean loaded, jint status, jstring value, jlong now)
{
    const auto watches = Get();
    const auto watch = Taken(ToString(env, key));
    if (!watches || !watch) return ToJava(env, json::object());
    const auto news = watches->Finish(*watch, { bool(loaded), status, ToString(env, value) }, now);
    if (!news) return ToJava(env, json::object());
    std::lock_guard lock(gLock);
    const auto notice = Notice(gProfile, *news);
    return ToJava(env, { { "title", notice.title }, { "body", notice.body }, { "locked", notice.locked } });
}
