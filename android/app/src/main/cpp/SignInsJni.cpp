// WPE calls the store on the authenticator thread and sends questions to
// the activity on the main thread. The sync worker uses the same store.
#include "SignInsJni.h"
#include "AppNetwork.h"
#include "core/WellKnown.h"
#include "wpe/PasskeyRecord.h"

#include <atomic>
#include <dlfcn.h>
#include <memory>
#include <set>
#include <thread>

namespace summit::android {
namespace {
using namespace sync;
JavaVM* gVM = nullptr;
jclass gBridge = nullptr;
jmethodID gProtect = nullptr, gRequest = nullptr;
std::shared_ptr<LocalSignIns> gSignIns;
std::atomic<bool> gBackingUp {false};

struct Env {
    JNIEnv* env = nullptr;
    bool attached = false;
    Env()
    {
        if (gVM && gVM->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED)
            attached = gVM->AttachCurrentThread(&env, nullptr) == JNI_OK;
    }
    ~Env()
    {
        if (attached) gVM->DetachCurrentThread();
    }
};

bool Protect(bool seal, std::string_view in, std::string& out)
{
    Env thread;
    auto* env = thread.env;
    if (!env || env->ExceptionCheck()) return false;
    auto bytes = env->NewByteArray(static_cast<jsize>(in.size()));
    bool ok = false;
    if (bytes) {
        env->SetByteArrayRegion(bytes, 0, static_cast<jsize>(in.size()), reinterpret_cast<const jbyte*>(in.data()));
        auto data = static_cast<jbyteArray>(env->CallStaticObjectMethod(gBridge, gProtect, static_cast<jboolean>(seal), bytes));
        env->DeleteLocalRef(bytes);
        if (data && !env->ExceptionCheck()) {
            const auto size = env->GetArrayLength(data);
            if (size > 0) {
                out.resize(size);
                env->GetByteArrayRegion(data, 0, size, reinterpret_cast<jbyte*>(out.data()));
                if (!seal) {
                    const jbyte zero[4096] {};
                    for (jsize at = 0; at < size; at += 4096)
                        env->SetByteArrayRegion(data, at, std::min<jsize>(size - at, 4096), zero);
                }
                ok = true;
            }
            env->DeleteLocalRef(data);
        }
    }
    if (!env->ExceptionCheck()) return ok;
    env->ExceptionClear();
    return false;
}

gboolean List(const char*, GPtrArray* sites, GPtrArray* ids, GPtrArray* records, gpointer context)
{
    std::vector<LocalPasskey> keys;
    if (!static_cast<LocalSignIns*>(context)->List(keys)) return FALSE;
    for (auto& item : keys) {
        g_autoptr(GVariant) fields = g_variant_ref_sink(wpe::EncodePasskey(item.data, item.eligible, item.backedUp));
        g_ptr_array_add(sites, g_strdup(item.data.site.c_str()));
        g_ptr_array_add(ids, g_strdup(Hex(item.data.id).c_str()));
        g_ptr_array_add(records, g_variant_get_data_as_bytes(fields));
        Erase(item.data.key);
        Erase(item.data.prf);
        Erase(item.data.blob);
    }
    return TRUE;
}

gboolean Add(const char*, const char* site, const char* id, GBytes* bytes, gpointer context)
{
    if (!site || !id || !bytes) return FALSE;
    g_autoptr(GVariant) fields = g_variant_ref_sink(g_variant_new_from_bytes(G_VARIANT_TYPE_VARDICT, bytes, FALSE));
    LocalPasskey item;
    if (!wpe::DecodePasskey(fields, site, id, item.data)) return FALSE;
    item.eligible = wpe::Flag(fields, "backup_eligible");
    item.backedUp = wpe::Flag(fields, "backed_up");
    return static_cast<LocalSignIns*>(context)->Put(item);
}

gboolean Remove(const char*, const char* site, const char* id, gpointer context)
{
    if (!site || !id || !IsHex(id, 32)) return FALSE;
    std::string binary;
    for (size_t i = 0; i < 32; i += 2) {
        auto nibble = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
        binary.push_back(static_cast<char>(nibble(id[i]) * 16 + nibble(id[i + 1])));
    }
    return static_cast<LocalSignIns*>(context)->Remove(site, binary);
}

struct Store {
    decltype(&List) list;
    decltype(&Add) add;
    decltype(&Remove) remove;
};
using Handler = void (*)(void*, const char*, GVariant*, gpointer);

using Fetcher = void (*)(void*, const char* url, const char* userAgent, guint64 token, gpointer);

struct Engine {
    void (*store)(const Store*, gpointer) = nullptr;
    void (*handler)(void*, Handler, gpointer, GDestroyNotify) = nullptr;
    void (*answer)(guint64, gint, gboolean) = nullptr;
    void (*provider)(guint64, const char*) = nullptr;
    void (*verifies)(gboolean) = nullptr;
    void (*backup)(int) = nullptr;
    void (*fetcher)(Fetcher, gpointer) = nullptr;
    void (*fetched)(guint64, guint, const char* mimeType, GBytes*, const char* error) = nullptr;
    const char* (*address)(void*) = nullptr;
    Engine()
    {
        void* wk = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
        if (!wk) return;
        store = reinterpret_cast<decltype(store)>(dlsym(wk, "webkit_summit_passkeys_set_store"));
        handler = reinterpret_cast<decltype(handler)>(dlsym(wk, "webkit_summit_web_view_set_passkey_handler"));
        answer = reinterpret_cast<decltype(answer)>(dlsym(wk, "webkit_summit_passkey_answer"));
        provider = reinterpret_cast<decltype(provider)>(dlsym(wk, "webkit_summit_passkey_answer_provider"));
        verifies = reinterpret_cast<decltype(verifies)>(dlsym(wk, "webkit_summit_passkeys_set_verifies_users"));
        backup = reinterpret_cast<decltype(backup)>(dlsym(wk, "webkit_summit_passkeys_set_backup_enabled"));
        fetcher = reinterpret_cast<decltype(fetcher)>(dlsym(wk, "webkit_summit_passkeys_set_fetcher"));
        fetched = reinterpret_cast<decltype(fetched)>(dlsym(wk, "webkit_summit_passkeys_fetched"));
        address = reinterpret_cast<decltype(address)>(dlsym(wk, "webkit_web_view_get_uri"));
    }
    explicit operator bool() const { return store && handler && answer && verifies && backup; }
};

const Engine& WebKit()
{
    static Engine engine;
    return engine;
}

// The views of the tabs that offer passkeys: ordinary ones. On the main thread.
std::set<void*> gViews;

// The list of sites that may use a passkey of another one (#888), as the
// ordinary tabs' pages are fetched. The answer goes back on the main thread.
void Fetch(void* view, const char* url, const char* userAgent, guint64 token, gpointer)
{
    if (!gViews.contains(view)) return WebKit().fetched(token, 0, nullptr, nullptr, "not from this tab");
    const char* page = WebKit().address(view);
    std::thread([page = std::string(page ? page : ""), url = std::string(url), userAgent = std::string(userAgent ? userAgent : ""), token] {
        struct Answer {
            guint64 token;
            summit::network::WellKnown response;
        };
        auto* answer = new Answer { token, summit::network::FetchWellKnown(page, url, userAgent, summit::android::OrdinaryWay()) };
        g_idle_add_full(G_PRIORITY_DEFAULT, [](gpointer data) -> gboolean {
            std::unique_ptr<Answer> answer(static_cast<Answer*>(data));
            const auto& response = answer->response;
            g_autoptr(GBytes) body = g_bytes_new(response.body.data(), response.body.size());
            WebKit().fetched(answer->token, response.status, response.mimeType.c_str(), body, response.error.empty() ? nullptr : response.error.c_str());
            return G_SOURCE_REMOVE;
        }, answer, nullptr);
    }).detach();
}

std::string Text(GVariant* message, const char* name)
{
    const char* value = "";
    g_variant_lookup(message, name, "&s", &value);
    return value;
}

void Request(void* view, const char* kind, GVariant* message, gpointer)
{
    if (!kind || std::string_view(kind) != "request" || !Text(message, "security_key_state").empty()) return;
    guint64 id = 0;
    if (!g_variant_lookup(message, "identifier", "t", &id) || !id) return;
    auto flag = [&](const char* name) { return wpe::Flag(message, name); };
    const bool withdrawn = flag("withdrawn");
    const bool create = flag("create");
    Json accounts = Json::array();
    g_autoptr(GVariant) entries = g_variant_lookup_value(message, "account_name", nullptr);
    if (entries && g_variant_is_of_type(entries, G_VARIANT_TYPE_STRING)) accounts.push_back(Text(message, "account_name"));
    else if (entries && g_variant_is_of_type(entries, G_VARIANT_TYPE_STRING_ARRAY)) {
        GVariantIter it;
        g_variant_iter_init(&it, entries);
        const char* name = nullptr;
        while (g_variant_iter_loop(&it, "&s", &name)) accounts.push_back(name);
    }
    // No silent registrations or delegated cross-site use. The system
    // provider is optional, including when running with an older engine.
    const auto origin = Text(message, "origin"), top = Text(message, "top_origin");
    const bool local = (!create && !accounts.empty()) || (create && !flag("exists") && flag("platform"));
    Json event {{"withdrawn", withdrawn}, {"create", create}, {"local", local}, {"allowed", !flag("conditional")
            && (top.empty() || top == origin)}, {"accounts", accounts}, {"user", Text(message, "user_name")},
        {"origin", origin}, {"site", Text(message, "rp_id")}, {"replaces", flag("replaces")}, {"backup", gBackingUp.load()}};
    if (WebKit().provider && flag("platform") && top.empty() && !origin.empty()) {
        event["options"] = Text(message, "provider_options");
        event["clientDataHash"] = Text(message, "client_data_hash");
    }
    Env thread;
    if (!thread.env) {
        if (!withdrawn) WebKit().answer(id, -1, FALSE);
        return;
    }
    auto* env = thread.env;
    jstring json = env->NewStringUTF(event.dump(-1, ' ', true).c_str());
    if (json) {
        env->CallStaticVoidMethod(gBridge, gRequest, reinterpret_cast<jlong>(view), static_cast<jlong>(id), json);
        env->DeleteLocalRef(json);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        if (!withdrawn) WebKit().answer(id, -1, FALSE);
    }
}
}

void InstallSignIns(JNIEnv* env, const std::filesystem::path& directory, sync::Stores& stores)
{
    if (!gBridge) {
        env->GetJavaVM(&gVM);
        jclass local = env->FindClass("works/airos/summit/core/SignIns");
        gBridge = static_cast<jclass>(env->NewGlobalRef(local));
        env->DeleteLocalRef(local);
        gProtect = env->GetStaticMethodID(gBridge, "protect", "(Z[B)[B");
        gRequest = env->GetStaticMethodID(gBridge, "request", "(JJLjava/lang/String;)V");
    }
    auto store = std::make_shared<LocalSignIns>(directory / "sign-ins.bin", Protect);
    stores.available |= Logins;
    stores.read = [store](uint32_t groups, Secrets& out) { return store->Read(groups, out); };
    stores.save = [store](uint32_t groups, const Secrets& before, const Secrets& after) {
        return store->Replace(groups, before, after);
    };
    stores.startedAgain = [store] { return store->StartedAgain(); };
    stores.merged = [store] { store->Merged(); };
    // The profile's Keystore key also keeps the vault unlocked across
    // restarts. It works only while the phone is unlocked.
    stores.protect = Protect;
    if (WebKit()) {
        static const Store hooks {List, Add, Remove};
        WebKit().store(&hooks, store.get());
        if (WebKit().fetcher && WebKit().fetched && WebKit().address) WebKit().fetcher(Fetch, nullptr);
        stores.available |= Passkeys;
        stores.enablePasskeyBackup = [](bool on) {
            gBackingUp = on;
            WebKit().backup(on);
        };
    }
    gSignIns = std::move(store);
}

std::shared_ptr<LocalSignIns> SignIns() { return gSignIns; }

#define SIGNIN_JNI(ret, name) extern "C" JNIEXPORT ret JNICALL Java_works_airos_summit_core_SignIns_##name

SIGNIN_JNI(void, attach)(JNIEnv*, jclass, jlong view, jboolean secure)
{
    if (!view || !gSignIns || !WebKit()) return;
    WebKit().verifies(secure);
    WebKit().handler(reinterpret_cast<void*>(view), Request, nullptr, nullptr);
    gViews.insert(reinterpret_cast<void*>(view));
}

// A tab without passkeys: its view may be where another one was before.
SIGNIN_JNI(void, without)(JNIEnv*, jclass, jlong view)
{
    gViews.erase(reinterpret_cast<void*>(view));
}

SIGNIN_JNI(jboolean, listUnopenable)(JNIEnv*, jclass)
{
    const auto store = gSignIns;
    return store && store->Unopenable();
}

// Keeps a list that no key of this device opens under another name (true): a new one begins, which Sync fills again.
SIGNIN_JNI(jboolean, setAsideList)(JNIEnv*, jclass)
{
    const auto store = gSignIns;
    return store && !store->SetAside().empty();
}

SIGNIN_JNI(void, answer)(JNIEnv*, jclass, jlong id, jint account, jboolean verified)
{
    if (WebKit()) WebKit().answer(id, account, verified);
}

SIGNIN_JNI(void, answerProvider)(JNIEnv* env, jclass, jlong id, jstring json)
{
    if (!WebKit() || !WebKit().provider) return;
    const char* response = env->GetStringUTFChars(json, nullptr);
    WebKit().provider(id, response);
    if (response) env->ReleaseStringUTFChars(json, response);
}
} // namespace summit::android
