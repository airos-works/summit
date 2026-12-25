// A page whose certificate could not be verified (#938): what the page in its
// place says (core/CertificateWarning.h), and the certificates the profile
// keeps as accepted. Kotlin: works.airos.summit.browser.CertificatesNative.
#include "core/CertificateWarning.h"
#include "core/Profile.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <ctime>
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

jstring ToJava(JNIEnv* env, const json& value)
{
    return env->NewStringUTF(value.dump(-1, ' ', true, json::error_handler_t::replace).c_str());
}

// GTlsCertificateFlags, and the engine's own (SoupNetworkSession.h).
unsigned Problems(unsigned errors)
{
    using namespace summit::certificateproblem;
    static constexpr struct { unsigned error, problem; } known[] {
        { 1, UnknownIssuer }, { 2, OtherSite }, { 4, NotYetValid }, { 8, Expired }, { 16, Revoked }, { 32, Insecure },
        { 1u << 24, NotLogged }, { 1u << 25, DistrustedIssuer } };
    unsigned problems = 0;
    for (const auto& one : known)
        if (errors & one.error)
            problems |= one.problem;
    return problems;
}

constexpr unsigned kSecureOnly = 1u << 26; // hostRequiresSecureTransportErrorSummit

} // namespace

#define SUMMIT_CERTIFICATES_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_CertificatesNative_##name

// kind: Tab.kind. own: a JSON list of the certificates accepted in the tab's
// own session, in memory. again: the engine has this certificate already and
// refused it all the same.
SUMMIT_CERTIFICATES_JNI(jstring, warning)(JNIEnv* env, jclass, jstring host, jint errors, jstring sha256, jint kind, jstring own, jboolean again)
{
    using Window = summit::CertificateFailure::Window;
    summit::CertificateFailure failure;
    failure.host = ToString(env, host);
    failure.problems = Problems(static_cast<unsigned>(errors));
    failure.sha256 = ToString(env, sha256);
    failure.forbidden = (static_cast<unsigned>(errors) & kSecureOnly) != 0;
    failure.window = kind == 2 ? Window::Tor : kind == 1 ? Window::Private : Window::Ordinary;
    if (kind != 2) {
        std::lock_guard lock(gLock);
        failure.accepted = gProfile.AcceptedCertificates(failure.host, std::time(nullptr));
    }
    if (const auto list = json::parse(ToString(env, own), nullptr, false); list.is_array())
        for (const auto& item : list)
            if (item.is_string())
                failure.accepted.push_back(item.get<std::string>());
    if (again)
        std::erase(failure.accepted, failure.sha256);
    const auto warning = summit::WarnOfCertificate(failure);
    return ToJava(env, { { "passes", warning.passes }, { "offered", warning.offered }, { "title", warning.title },
        { "paragraphs", warning.paragraphs }, { "button", warning.button } });
}

// The profile keeps it for a week; the app saves.
SUMMIT_CERTIFICATES_JNI(void, accept)(JNIEnv* env, jclass, jstring host, jstring sha256, jstring subject)
{
    std::lock_guard lock(gLock);
    gProfile.TrustCertificate({ ToString(env, host), ToString(env, sha256), ToString(env, subject), static_cast<int64_t>(std::time(nullptr)) });
}

SUMMIT_CERTIFICATES_JNI(jstring, accepted)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    json list = json::array();
    for (const auto& one : gProfile.trustedCertificates)
        if (!summit::TrustedCertificateExpired(one, std::time(nullptr)))
            list.push_back({ { "host", one.host }, { "sha256", one.sha256 }, { "subject", one.subject }, { "added", one.added } });
    return ToJava(env, list);
}
