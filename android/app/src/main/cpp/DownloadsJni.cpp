// The Android app's bridge to the list of downloads kept with the profile
// (#950, core/DownloadHistory.h; as linux/common/Downloads.cpp). Kotlin:
// works.airos.summit.browser.DownloadsNative.
#include "core/DownloadHistory.h"

#include <jni.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using nlohmann::json;
using summit::DownloadRecord;
using State = summit::DownloadStatus::State;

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

#define SUMMIT_DOWNLOADS_JNI(type, name) \
    extern "C" JNIEXPORT type JNICALL Java_works_airos_summit_browser_DownloadsNative_##name

// The kept downloads, newest first: [{"url", "path", "name", "state"
// ("done", "failed", "cancelled" or "stopped", as Summit ended while it
// ran), "received", "error"}]. Bytes and not a Java string, whose UTF-8
// cannot say every file name.
SUMMIT_DOWNLOADS_JNI(jbyteArray, load)(JNIEnv* env, jclass, jstring file)
{
    std::ifstream in(ToString(env, file), std::ios::binary);
    std::stringstream text;
    if (in)
        text << in.rdbuf();
    json list = json::array();
    for (const auto& record : summit::DecodeDownloads(text.str())) {
        const char* state = record.state == State::Succeeded ? "done" : record.state == State::Cancelled ? "cancelled"
            : record.state == State::Paused ? "stopped" : "failed";
        list.push_back({ { "url", record.url }, { "path", record.path }, { "name", record.filename }, { "state", state },
            { "received", record.received }, { "error", record.error }, { "started", record.started }, { "finished", record.finished } });
    }
    const std::string answer = list.dump(-1, ' ', false, json::error_handler_t::replace);
    jbyteArray bytes = env->NewByteArray(static_cast<jsize>(answer.size()));
    if (bytes)
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(answer.size()), reinterpret_cast<const jbyte*>(answer.data()));
    return bytes;
}

// Writes the list (the same entries, "active" for one that runs) in one step.
SUMMIT_DOWNLOADS_JNI(jboolean, save)(JNIEnv* env, jclass, jstring file, jbyteArray list)
{
    std::string text(static_cast<size_t>(env->GetArrayLength(list)), '\0');
    env->GetByteArrayRegion(list, 0, static_cast<jsize>(text.size()), reinterpret_cast<jbyte*>(text.data()));
    const json items = json::parse(text, nullptr, false);
    if (!items.is_array())
        return false;
    std::vector<DownloadRecord> records;
    for (const auto& item : items) {
        DownloadRecord record;
        const std::string state = item.value("state", "");
        record.state = state == "done" ? State::Succeeded : state == "cancelled" ? State::Cancelled
            : state == "active" ? State::Active : State::Failed;
        record.url = item.value("url", "");
        record.path = item.value("path", "");
        record.filename = item.value("name", "");
        record.received = item.value("received", uint64_t(0));
        record.error = item.value("error", "");
        record.started = item.value("started", int64_t(0));
        record.finished = item.value("finished", int64_t(0));
        records.push_back(std::move(record));
    }
    const std::filesystem::path path = ToString(env, file);
    auto temporary = path;
    temporary += ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << summit::EncodeDownloads(records);
        if (!out.flush())
            return false;
    }
    std::error_code error;
    std::filesystem::rename(temporary, path, error);
    return !error;
}
