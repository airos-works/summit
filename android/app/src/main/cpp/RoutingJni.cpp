// The Android app's link rules (#715, core/LinkRouting.h): where a link opens,
// and hosts rewritten before they load. Kotlin:
// works.airos.summit.browser.RoutingNative.
#include "core/LinkRouting.h"
#include "core/PrivacyStats.h"
#include "core/Profile.h"

#include <jni.h>

#include <mutex>
#include <string>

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

#define ROUTING_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_RoutingNative_##name

// 1: rules or a fallback, 2: rewrites.
ROUTING_JNI(jint, inUse)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    const auto& links = gProfile.linkRouting;
    const bool routes = !links.rules.empty() || links.fallback.target != summit::routing::Target::Default;
    return (routes ? 1 : 0) | (links.rewrites.empty() ? 0 : 2);
}

ROUTING_JNI(jstring, rules)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    return ToJava(env, summit::routing::ToJson(gProfile.linkRouting));
}

ROUTING_JNI(void, setRules)(JNIEnv* env, jclass, jstring text)
{
    const auto rules = json::parse(ToString(env, text), nullptr, false);
    if (!rules.is_object())
        return;
    std::lock_guard lock(gLock);
    gProfile.linkRouting = summit::routing::FromJson(rules);
}

// {"to", "container", "profile", "rule"}; page is the page a link was followed
// in, empty for a link from another app. Links within a site have no rule.
ROUTING_JNI(jstring, route)(JNIEnv* env, jclass, jstring url, jstring app, jstring page)
{
    const auto from = ToString(env, page);
    const summit::routing::Link link { ToString(env, url), ToString(env, app), from.empty() };
    std::lock_guard lock(gLock);
    summit::routing::Decision decision;
    if (from.empty() || summit::RegistrableDomain(from) != summit::RegistrableDomain(link.url))
        decision = summit::routing::Route(gProfile.linkRouting, link);
    return ToJava(env, { { "to", summit::routing::TargetName(decision.target) }, { "container", decision.container },
        { "profile", decision.profile }, { "rule", decision.rule } });
}

// [the address to load instead], or [].
ROUTING_JNI(jstring, rewrite)(JNIEnv* env, jclass, jstring url)
{
    std::lock_guard lock(gLock);
    const auto rewritten = summit::routing::Rewrite(gProfile.linkRouting, ToString(env, url));
    return ToJava(env, rewritten ? json::array({ *rewritten }) : json::array());
}

ROUTING_JNI(jstring, explain)(JNIEnv* env, jclass, jstring url, jstring app)
{
    std::lock_guard lock(gLock);
    return ToJava(env, json::array({ summit::routing::Explain(gProfile.linkRouting, { ToString(env, url), ToString(env, app), true }) }));
}

// Why a rule or a rewrite ({"from", "to"}) cannot be saved: [words], [""] when it can.
ROUTING_JNI(jstring, problem)(JNIEnv* env, jclass, jstring text)
{
    const auto item = json::parse(ToString(env, text), nullptr, false);
    const auto field = [&](const char* key) { return item.is_object() ? item.value(key, std::string()) : std::string(); };
    if (item.is_object() && item.contains("from"))
        return ToJava(env, json::array({ summit::routing::Problem(summit::routing::HostRewrite { true, field("from"), field("to") }) }));
    summit::routing::Rule rule;
    rule.text = field("text");
    rule.source = field("source");
    for (const auto match : { summit::routing::Match::Any, summit::routing::Match::Site, summit::routing::Match::Pattern, summit::routing::Match::Contains })
        if (field("match") == summit::routing::MatchName(match))
            rule.match = match;
    return ToJava(env, json::array({ summit::routing::Problem(rule) }));
}
