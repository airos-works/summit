// Sites that are apps, for the Home screen (#951): what the shared manifest
// rules (core/WebAppManifest.h) make of a page, and the app's icon. Kotlin:
// works.airos.summit.browser.WebAppsNative.
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include "core/WebAppIcon.h"
#include "core/WebAppManifest.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <chrono>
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

size_t Collect(char* data, size_t size, size_t count, void* target)
{
    auto* body = static_cast<std::string*>(target);
    if (body->size() + size * count > (4u << 20))
        return 0;
    body->append(data, size * count);
    return size * count;
}

} // namespace

#define WEB_APPS_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_WebAppsNative_##name

// {name, url, scope, icon, display}; an empty name when the page cannot be kept.
WEB_APPS_JNI(jstring, plan)(JNIEnv* env, jclass, jstring page)
{
    const auto plan = summit::PlanWebApp(ToString(env, page));
    const json answer = { { "name", plan.name }, { "url", plan.startURL }, { "scope", plan.scope }, { "icon", plan.iconURL }, { "display", plan.display } };
    // ASCII only: NewStringUTF takes modified UTF-8.
    return env->NewStringUTF(answer.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// The picture at an address the page names, or null. On a thread of its own.
WEB_APPS_JNI(jbyteArray, icon)(JNIEnv* env, jclass, jstring pageAddress, jstring address)
{
    const auto page = ToString(env, pageAddress), url = ToString(env, address);
    std::string body;
    summit::network::OwnRequest request(url);
    if (!request.Handle())
        return nullptr;
    request.Protocols("http,https", summit::network::RedirectProtocols(url), 5);
    request.OnlyIf([&page](const std::string& to, const std::string& connected) { return summit::MayFetchForPage(page, to, connected); });
    request.Body(Collect, &body);
    request.TimeLimit(std::chrono::seconds(5));
    if (request.Perform() != CURLE_OK || request.Status() < 200 || request.Status() >= 300 || body.empty())
        return nullptr;
    auto bytes = env->NewByteArray(static_cast<jsize>(body.size()));
    if (bytes)
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(body.size()), reinterpret_cast<const jbyte*>(body.data()));
    return bytes;
}
