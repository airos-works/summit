// Links for other apps (#815, core/ExternalLinks.h and core/AndroidIntent.h):
// what a link asks for, whether to ask the person, and the words. Kotlin:
// works.airos.summit.browser.ExternalLinksNative.
#include "core/AndroidIntent.h"
#include "core/ExternalLinks.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <mutex>
#include <string>

using nlohmann::json;
namespace links = summit::externallinks;
namespace intents = summit::androidintent;

// SummitCoreJni.cpp's profile, and its lock.
extern std::mutex gLock;
extern summit::Profile gProfile;

namespace {

std::string ToString(JNIEnv* env, jbyteArray value)
{
    std::string text(value ? env->GetArrayLength(value) : 0, '\0');
    if (!text.empty())
        env->GetByteArrayRegion(value, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
    return text;
}

// ASCII only: NewStringUTF takes modified UTF-8.
jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

links::Request RequestOf(const json& value)
{
    links::Request request;
    request.scheme = value.value("scheme", "");
    request.origin = summit::ProtocolOrigin(value.value("page", ""));
    request.gesture = value.value("gesture", false);
    request.otherFrame = value.value("otherFrame", false);
    request.privateWindow = value.value("private", false);
    request.shown = value.value("shown", false);
    request.asked = value.value("asked", false);
    return request;
}

} // namespace

#define LINKS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_ExternalLinksNative_##name

LINKS_JNI(jboolean, own)(JNIEnv* env, jclass, jbyteArray address)
{
    return links::Own(ToString(env, address));
}

// Null for an address that a page loads. Else {url, scheme, package, web}: the
// address as an app gets it, empty when none may; the web page to load when no
// app takes it.
LINKS_JNI(jstring, link)(JNIEnv* env, jclass, jbyteArray address)
{
    const auto url = ToString(env, address);
    if (!links::Is(url))
        return nullptr;
    intents::Link link { url, {}, {} };
    if (summit::URLScheme(url) == "intent") {
        link = intents::Parse(url).value_or(intents::Link {});
        // A web page is Summit's own to show, also when the link names an app.
        if (intents::IsWeb(link.url)) {
            if (link.fallback.empty())
                link.fallback = link.url;
            link.url.clear();
        }
    }
    const auto scheme = summit::URLScheme(link.url);
    const bool may = links::MayHandOn(link.url) && !intents::Refused(scheme);
    return ToJava(env, { { "url", may ? links::ForProgram(link.url) : "" }, { "scheme", scheme }, { "package", link.package }, { "web", link.fallback } });
}

// {answer: refuse, ask or open, title, text, option, none, failed}
LINKS_JNI(jstring, decide)(JNIEnv* env, jclass, jbyteArray value)
{
    const auto j = json::parse(ToString(env, value), nullptr, false);
    const auto request = RequestOf(j.is_object() ? j : json::object());
    const auto program = summit::DisplayText(j.is_object() ? j.value("program", "") : "", 80);
    links::Answer answer;
    {
        std::lock_guard lock(gLock);
        answer = links::Decide(request, gProfile);
    }
    return ToJava(env, { { "answer", answer == links::Answer::Open ? "open" : answer == links::Answer::Ask ? "ask" : "refuse" },
        { "title", links::Title(program) }, { "text", links::Text(request.origin, program, j.is_object() ? j.value("url", "") : "") },
        { "option", links::Option(request) }, { "none", links::NoProgram(request.scheme) }, { "failed", links::DidNotStart() } });
}

LINKS_JNI(jboolean, allow)(JNIEnv* env, jclass, jbyteArray scheme, jbyteArray page, jboolean allowed)
{
    std::lock_guard lock(gLock);
    return gProfile.AllowExternalApplication(ToString(env, scheme), summit::ProtocolOrigin(ToString(env, page)), allowed);
}
