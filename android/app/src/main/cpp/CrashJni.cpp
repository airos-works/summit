// The Android app's bridge to the report after a crash (#956,
// core/CrashReport.h). Kotlin: works.airos.summit.browser.CrashNative.
#include "core/CrashReport.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>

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

} // namespace

// {"title", "question", "send", "dontSend", "neverAsk", "text", "form"} of a
// crash: the signal, or the exception's class, and the code's places, one a line.
extern "C" JNIEXPORT jstring JNICALL Java_works_airos_summit_browser_CrashNative_report(JNIEnv* env, jclass, jint signal,
    jstring exception, jstring frames, jstring version, jstring system)
{
    namespace crash = summit::crash;
    crash::Report report;
    report.signal = signal;
    report.exception = ToString(env, exception);
    const auto lines = ToString(env, frames);
    for (size_t at = 0; at < lines.size();) {
        const auto end = std::min(lines.find('\n', at), lines.size());
        if (end > at)
            report.frames.push_back(lines.substr(at, end - at));
        at = end + 1;
    }
    const crash::About about { ToString(env, version), ToString(env, system) };
    return env->NewStringUTF(nlohmann::json({ { "title", crash::kTitle }, { "question", crash::kQuestion }, { "send", crash::kSend },
        { "dontSend", crash::kDontSend }, { "neverAsk", crash::kNeverAsk }, { "text", crash::Text(report, about) },
        { "form", crash::IssueURL(report, about) } }).dump().c_str());
}
