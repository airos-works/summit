// The Android app's pictures of a page (#711, core/PageCapture.h). Kotlin:
// works.airos.summit.browser.CaptureNative.
#include "core/PageCapture.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <ctime>
#include <string>

using nlohmann::json;
namespace capture = summit::pagecapture;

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

// The engine paints the whole document as one picture, and a phone has less
// memory for it.
constexpr int64_t kPixels = 40'000'000;

} // namespace

#define CAPTURE_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_browser_CaptureNative_##name

// {"world", "prepare", "hideFixed", "metrics", "restore"}
CAPTURE_JNI(jstring, scripts)(JNIEnv* env, jclass)
{
    return ToJava(env, { { "world", capture::kWorldName }, { "prepare", capture::kPrepareScript },
        { "hideFixed", capture::kHideFixedScript }, { "metrics", capture::kMetricsScript }, { "restore", capture::kRestoreScript } });
}

// {"scrollsInside", "tooTall", "message", "height"}: height is what fits, in
// CSS pixels. {} when there is nothing to capture.
CAPTURE_JNI(jstring, plan)(JNIEnv* env, jclass, jstring metricsText, jdouble scale)
{
    const auto metrics = capture::ParseMetrics(ToString(env, metricsText));
    if (!metrics)
        return ToJava(env, json::object());
    const auto plan = capture::PlanFullPage(*metrics, { 1, scale }, { kPixels });
    if (plan.tiles.empty())
        return ToJava(env, json::object());
    return ToJava(env, { { "scrollsInside", metrics->scrollsInside }, { "tooTall", plan.tooTall }, { "message", capture::Message(plan) },
        { "height", static_cast<int>(plan.pixelHeight / scale) } });
}

CAPTURE_JNI(jstring, fileName)(JNIEnv* env, jclass, jstring title, jstring url)
{
    const std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    return ToJava(env, json::array({ capture::FileName(ToString(env, title), ToString(env, url), local) }));
}
