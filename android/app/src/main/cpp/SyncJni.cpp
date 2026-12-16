// The settings page and the profile worker use the same controls and
// consent rules as the other Summit front ends. Only row descriptions go
// through JSON. A password is always a transient UTF-8 byte array.
#include "SyncJni.h"
#include "SignInsJni.h"
#include "core/Address.h"
#include "core/FormHistory.h"
#include "core/Profile.h"
#include "core/SavedDetails.h"
#include "ui/PageScripts.h"
#include "core/ProfileWriter.h"
#include "core/SyncPanel.h"
#include "core/SyncVault.h"

#include <mutex>
#include <nlohmann/json.hpp>

extern std::mutex gLock;
extern summit::Profile gProfile;
extern summit::ProfileWriter gProfileWriter;

namespace summit::android {
namespace {
namespace ss = summit::sync;
std::filesystem::path gPath;
std::unique_ptr<FormHistory> gForms;
std::unique_ptr<ss::Service> gService;
std::unique_ptr<ss::Panel> gPanel;
jlong gRevision = 0;
jlong gSerial = 0;
std::map<jlong, ss::DetailOffer> gOffers;
std::map<jlong, ss::SignInSummary> gSummaries;

uint32_t Enabled()
{
    if (!gService) return 0;
    const auto status = gService->GetStatus();
    return status.connected && !status.locked ? status.categories & (ss::Logins | ss::Forms) : 0;
}

std::string UTF8(JNIEnv* env, jbyteArray bytes)
{
    const auto count = bytes ? env->GetArrayLength(bytes) : 0;
    if (!count || count > 256 * 1024) return {};
    std::string value(count, '\0');
    env->GetByteArrayRegion(bytes, 0, count, reinterpret_cast<jbyte*>(value.data()));
    return value;
}

const char* Kind(ss::RowKind kind)
{
    using K = ss::RowKind;
    switch (kind) {
        case K::Heading: return "heading";
        case K::Note: return "note";
        case K::Problem: return "problem";
        case K::Provider: return "provider";
        case K::Interval: return "interval";
        case K::Text: return "text";
        case K::Password: return "password";
        case K::Choice: return "choice";
        case K::Primary: return "primary";
        case K::Button: return "button";
    }
    return "";
}
}

void OpenSync(JNIEnv* env, const std::filesystem::path& profile, const std::filesystem::path& helper, bool available)
{
    gOffers.clear();
    gSummaries.clear();
    gPanel.reset();
    gService.reset();
    gForms.reset();
    gPath = profile;
    if (!available || helper.empty()) return;
    const auto dir = profile.parent_path();
    gForms = std::make_unique<FormHistory>(dir / "form-history.json", true);
    ss::Stores stores;
    stores.forms = gForms.get();
    InstallSignIns(env, dir, stores);
    gService = std::make_unique<ss::Service>(dir, helper, std::move(stores));
}

#define SYNC_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_core_SummitCore_##name

SYNC_JNI(jint, syncTick)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (!gService) return 0;
    const auto changed = gService->Process(gProfile, gProfileWriter, gPath);
    if (changed & ss::Preferences) SetSearchEngine(gProfile.searchEngine, gProfile.searchEngineFallback);
    // Keep pumping an in-flight transfer through the final save, even if
    // the activity stopped while the user was waiting.
    return static_cast<jint>(changed) | (gService->GetStatus().busy ? 0x100 : 0) | (Enabled() << 12);
}

// In the foreground: unlock with the keys Android Keystore kept, if any.
SYNC_JNI(void, syncResume)(JNIEnv*, jclass)
{
    std::lock_guard lock(gLock);
    if (gService) gService->Resume();
}

SYNC_JNI(jstring, syncAuthorization)(JNIEnv* env, jclass)
{
    std::lock_guard lock(gLock);
    if (!gService) return nullptr;
    auto url = gService->TakeAuthorizationURL();
    return url.empty() ? nullptr : env->NewStringUTF(url.c_str());
}

SYNC_JNI(jstring, syncPage)(JNIEnv* env, jclass, jboolean reset)
{
    std::lock_guard lock(gLock);
    if (reset || !gPanel) gPanel = std::make_unique<ss::Panel>(gService.get());
    if (!gPanel->Refresh()) return nullptr;
    nlohmann::json rows = nlohmann::json::array();
    for (const auto& row : gPanel->Rows()) {
        auto options = nlohmann::json::array();
        for (const auto& option : row.options) options.push_back({option.id, option.label});
        rows.push_back({Kind(row.kind), row.id, row.label, row.value, std::move(options)});
    }
    nlohmann::json doc {{"revision", ++gRevision}, {"rows", std::move(rows)}};
    return env->NewStringUTF(doc.dump(-1, ' ', true).c_str());
}

// Returns true only when enabling sign-in sync requires confirmation.
// A delayed response cannot operate on a new screen.
SYNC_JNI(jboolean, syncPress)(JNIEnv* env, jclass, jlong revision, jint index, jobjectArray values, jboolean confirmed)
{
    std::lock_guard lock(gLock);
    if (!gPanel || !values || revision != gRevision || index < 0) return false;
    const auto& rows = gPanel->Rows();
    if (static_cast<size_t>(index) >= rows.size() || static_cast<size_t>(env->GetArrayLength(values)) != rows.size()) return false;
    const auto read = [&](const std::string& id) -> std::string {
        for (size_t n = 0; n < rows.size(); ++n) {
            if (rows[n].id != id) continue;
            auto bytes = static_cast<jbyteArray>(env->GetObjectArrayElement(values, n));
            if (!bytes) return {};
            auto size = env->GetArrayLength(bytes);
            std::string field(size > 16384 ? 0 : size, '\0');
            if (!field.empty())
                env->GetByteArrayRegion(bytes, 0, size, reinterpret_cast<jbyte*>(field.data()));
            env->DeleteLocalRef(bytes);
            return field;
        }
        return {};
    };
    const auto& action = rows[index].id;
    if (!confirmed && gPanel->NeedsVerification(action, read)) return true;
    gPanel->Press(action, read);
    return false;
}

// A screen gets a fresh handle for each entry. The credential, including
// the ID of a passkey, stays in native storage.
SYNC_JNI(jstring, savedSignIns)(JNIEnv* env, jclass)
{
    try {
        std::unique_lock lock(gLock);
        gSummaries.clear();
        auto store = SignIns();
        if (!gService || !store) return nullptr;
        lock.unlock();
        std::vector<ss::SignInSummary> entries;
        if (!store->Summaries(entries)) return nullptr;
        auto rows = nlohmann::json::array();
        lock.lock();
        if (!gService || SignIns() != store) return nullptr;
        for (auto& entry : entries) {
            auto id = ++gSerial;
            rows.push_back({{"id", id}, {"site", entry.site}, {"user", DisplayText(entry.user, 150)},
                {"passkey", !entry.id.empty()}, {"created", entry.created / 1000},
                {"eligible", entry.eligible}, {"backedUp", entry.backedUp}});
            gSummaries.emplace(id, std::move(entry));
        }
        return env->NewStringUTF(rows.dump(-1, ' ', true).c_str());
    } catch (...) {
        return nullptr;
    }
}

SYNC_JNI(jboolean, forgetSignIn)(JNIEnv*, jclass, jlong id)
{
    try {
        std::unique_lock lock(gLock);
        auto entry = gSummaries.extract(id);
        auto store = SignIns();
        if (!gService || !store || !entry) return false;
        lock.unlock();
        return store->Forget(entry.mapped());
    } catch (...) {
        return false;
    }
}

SYNC_JNI(jbyteArray, detailScript)(JNIEnv* env, jclass, jboolean passwords)
{
    const auto script = SavedDetailsScript(passwords);
    auto bytes = env->NewByteArray(script.size());
    if (bytes) env->SetByteArrayRegion(bytes, 0, script.size(), reinterpret_cast<const jbyte*>(script.data()));
    return bytes;
}

// Invoked from a background dispatcher. Hold the profile lock only
// while accessing the live profile, never while Android Keystore runs.
SYNC_JNI(jstring, offerDetails)(JNIEnv* env, jclass, jbyteArray url, jboolean secure, jboolean passwords, jbyteArray body)
{
    try {
        auto text = UTF8(env, body);
        auto message = nlohmann::json::parse(text, nullptr, false);
        ss::Erase(text);
        ss::DetailOffer offer;
        std::unique_lock lock(gLock);
        const auto group = passwords ? ss::Logins : ss::Forms;
        auto store = SignIns();
        if (!(Enabled() & group) || !gForms || !store) return nullptr;
        offer = ss::Details(gProfile, *gForms, group, UTF8(env, url), secure, passwords, message);
        if (offer.kind == ss::DetailOffer::None) return nullptr;
        if (offer.SignIn()) {
            lock.unlock();
            if (!ss::PopulateSignIns(offer, *store)) return nullptr;
            lock.lock();
            if (!(Enabled() & group) || SignIns() != store) return nullptr;
        }
        nlohmann::json choices = nlohmann::json::array();
        for (const auto& entry : offer.entries) choices.push_back({entry.label, entry.detail});
        const auto serial = ++gSerial;
        nlohmann::json description {{"id", serial}, {"origin", offer.origin}, {"saving", offer.Saving()},
            {"update", offer.update}, {"summary", offer.summary}, {"choices", choices}};
        if (gOffers.size() >= 4) gOffers.erase(gOffers.begin());
        gOffers.emplace(serial, std::move(offer));
        return env->NewStringUTF(description.dump(-1, ' ', true).c_str());
    } catch (...) {
        return nullptr;
    }
}

SYNC_JNI(jstring, answerDetails)(JNIEnv* env, jclass, jlong id, jint choice, jbyteArray url, jboolean secure)
{
    try {
        std::unique_lock lock(gLock);
        auto entry = gOffers.extract(id);
        if (!entry || choice < 0) return nullptr;
        auto& offer = entry.mapped();
        const auto group = offer.SignIn() ? ss::Logins : ss::Forms;
        auto store = SignIns();
        if (!(Enabled() & group) || !store || !offer.Matches(UTF8(env, url), secure)) return nullptr;
        if (offer.kind == ss::DetailOffer::SaveAddress) {
            if (!ss::SaveAddress(offer, gProfile)) return nullptr;
            gProfileWriter.Schedule(gProfile, gPath);
            return env->NewStringUTF("");
        }
        lock.unlock();
        if (offer.kind == ss::DetailOffer::SavePassword)
            return store->Save(offer.login) ? env->NewStringUTF("") : nullptr;
        auto result = ss::FillDetail(offer, choice, *store);
        if (result.empty()) return nullptr;
        // JSON for addresses can contain normal UTF-8. Escape it for JNI.
        auto ascii = nlohmann::json::parse(result).dump(-1, ' ', true);
        auto reply = env->NewStringUTF(ascii.c_str());
        ss::Erase(result);
        ss::Erase(ascii);
        return reply;
    } catch (...) {
        return nullptr;
    }
}
} // namespace summit::android
