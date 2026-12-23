// Servers and proxies that ask for a name and password (#800,
// core/HttpSignIn.h): whether to ask the person, the words of the question,
// and a name and password that an address had. Kotlin:
// works.airos.summit.browser.HttpSignInNative.
#include "core/HttpSignIn.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <string>

using nlohmann::json;
namespace signin = summit::httpsignin;

namespace {

// UTF-8: a realm holds the server's own words.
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

signin::Request RequestOf(const json& value)
{
    signin::Request request;
    request.host = value.value("host", "");
    request.port = value.value("port", 0);
    request.realm = value.value("realm", "");
    request.proxy = value.value("proxy", false);
    request.secure = value.value("secure", false);
    request.basic = value.value("basic", true);
    request.failed = value.value("failed", false);
    return request;
}

} // namespace

#define SIGN_IN_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_HttpSignInNative_##name

SIGN_IN_JNI(jboolean, asks)(JNIEnv* env, jclass, jbyteArray request, jbyteArray page)
{
    const auto value = json::parse(ToString(env, request), nullptr, false);
    return value.is_object() && signin::Asks(RequestOf(value), ToString(env, page));
}

SIGN_IN_JNI(jstring, question)(JNIEnv* env, jclass, jbyteArray request)
{
    const auto value = json::parse(ToString(env, request), nullptr, false);
    const auto asked = RequestOf(value.is_object() ? value : json::object());
    return ToJava(env, { { "heading", signin::Heading(asked) }, { "lines", signin::Lines(asked) } });
}

// Null for an address without them.
SIGN_IN_JNI(jstring, take)(JNIEnv* env, jclass, jbyteArray address)
{
    auto url = ToString(env, address);
    const auto taken = signin::TakeFromAddress(url);
    if (!taken)
        return nullptr;
    return ToJava(env, { { "url", url }, { "server", taken->server }, { "user", taken->user }, { "password", taken->password } });
}

SIGN_IN_JNI(jboolean, fills)(JNIEnv* env, jclass, jbyteArray server, jbyteArray request)
{
    const auto value = json::parse(ToString(env, request), nullptr, false);
    return value.is_object() && signin::Fills({ ToString(env, server), {}, {} }, RequestOf(value));
}
