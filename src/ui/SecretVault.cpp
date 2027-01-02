#include "WatchedKeyStore.h"
#include "SecretVault.h"
#include "AutoFillStore.h"
#include "FingerprintReader.h"
#include "PasswordStore.h"
#include <WebKit/WebKitView.h>
#include <Button.h>
#include <DataIO.h>
#include <Key.h>
#include <KeyStore.h>
#include <LayoutBuilder.h>
#include <MessageRunner.h>
#include <OS.h>
#include <StringView.h>
#include <TextControl.h>
#include <Window.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#include <openssl/rand.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>

namespace summit {
const char* KeyringName(const char* base)
{
    static std::mutex lock;
    static std::map<std::string, std::string> names;
    std::lock_guard guard(lock);
    auto& name = names[base];
    if (name.empty()) name = std::string(base) + (std::getenv("SUMMIT_KEYRING_SUFFIX") ? std::getenv("SUMMIT_KEYRING_SUFFIX") : "");
    return name.c_str();
}
}

namespace summit::vault {
namespace {
#define kKeyring KeyringName("Summit")
constexpr const char* kVaultKey = "summit-vault";
constexpr std::string_view kPrefix = "summit-sealed:1:";
constexpr std::string_view kWrapContext = "summit vault key";
constexpr size_t kKeySize = 32, kNonceSize = 12, kTagSize = 16;
constexpr bigtime_t kConfirmedFor = 5 * 60 * 1000000LL;

enum class State { Unknown, Empty, Open, Locked, Failed };
std::mutex gLock;
State gState = State::Unknown;
std::array<uint8_t, kKeySize> gKey {};
BMessage gRecord;
bigtime_t gConfirmed = 0;
std::function<void()> gUnlocked;

using Key = std::array<uint8_t, kKeySize>;

// nonce | ciphertext | tag, with AES-256-GCM.
std::string SealWith(const Key& key, std::string_view plain, std::string_view context)
{
    std::string out(kNonceSize + plain.size() + kTagSize, '\0');
    auto* bytes = reinterpret_cast<unsigned char*>(out.data());
    if (RAND_bytes(bytes, kNonceSize) != 1) return {};
    EVP_CIPHER_CTX* cipher = EVP_CIPHER_CTX_new();
    int length = 0;
    bool ok = cipher && EVP_EncryptInit_ex(cipher, EVP_aes_256_gcm(), nullptr, key.data(), bytes) == 1
        && EVP_EncryptUpdate(cipher, nullptr, &length, reinterpret_cast<const unsigned char*>(context.data()), context.size()) == 1
        && EVP_EncryptUpdate(cipher, bytes + kNonceSize, &length, reinterpret_cast<const unsigned char*>(plain.data()), plain.size()) == 1
        && EVP_EncryptFinal_ex(cipher, bytes + kNonceSize + length, &length) == 1
        && EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_GET_TAG, kTagSize, bytes + kNonceSize + plain.size()) == 1;
    EVP_CIPHER_CTX_free(cipher);
    return ok ? out : std::string();
}

bool OpenWith(const Key& key, std::string_view sealed, std::string_view context, std::string& plain)
{
    if (sealed.size() < kNonceSize + kTagSize) return false;
    const auto* bytes = reinterpret_cast<const unsigned char*>(sealed.data());
    const size_t size = sealed.size() - kNonceSize - kTagSize;
    std::string out(size, '\0');
    EVP_CIPHER_CTX* cipher = EVP_CIPHER_CTX_new();
    int length = 0;
    bool ok = cipher && EVP_DecryptInit_ex(cipher, EVP_aes_256_gcm(), nullptr, key.data(), bytes) == 1
        && EVP_DecryptUpdate(cipher, nullptr, &length, reinterpret_cast<const unsigned char*>(context.data()), context.size()) == 1
        && EVP_DecryptUpdate(cipher, reinterpret_cast<unsigned char*>(out.data()), &length, bytes + kNonceSize, size) == 1
        && EVP_CIPHER_CTX_ctrl(cipher, EVP_CTRL_GCM_SET_TAG, kTagSize, const_cast<unsigned char*>(bytes + kNonceSize + size)) == 1
        && EVP_DecryptFinal_ex(cipher, reinterpret_cast<unsigned char*>(out.data()) + length, &length) == 1;
    EVP_CIPHER_CTX_free(cipher);
    if (!ok) {
        OPENSSL_cleanse(out.data(), out.size());
        return false;
    }
    plain = std::move(out);
    return true;
}

std::string Base64(std::string_view data)
{
    std::string out(4 * ((data.size() + 2) / 3) + 1, '\0');
    const int length = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(out.data()), reinterpret_cast<const unsigned char*>(data.data()), data.size());
    out.resize(length > 0 ? length : 0);
    return out;
}

bool Unbase64(std::string_view text, std::string& out)
{
    if (text.empty() || text.size() % 4) return false;
    out.assign(3 * text.size() / 4, '\0');
    const int length = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(out.data()), reinterpret_cast<const unsigned char*>(text.data()), text.size());
    if (length < 0) return false;
    size_t padding = 0;
    while (padding < 2 && text[text.size() - 1 - padding] == '=') ++padding;
    out.resize(length - padding);
    return true;
}

// The key that wraps the data key, from the primary password and the
// record's salt and parameters.
bool Derive(const std::string& password, const BMessage& record, Key& out)
{
    const void* salt = nullptr;
    ssize_t saltSize = 0;
    if (record.FindData("salt", B_RAW_TYPE, &salt, &saltSize) != B_OK || saltSize < 16) return false;
    const std::string kdf = record.GetString("kdf", "");
    if (kdf == "argon2id") {
        EVP_KDF* algorithm = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
        EVP_KDF_CTX* context = algorithm ? EVP_KDF_CTX_new(algorithm) : nullptr;
        uint32_t passes = record.GetUInt32("passes", 3), memory = record.GetUInt32("memory", 65536), lanes = 1, threads = 1;
        OSSL_PARAM params[] = {
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<char*>(password.data()), password.size()),
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<void*>(salt), saltSize),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
            OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_THREADS, &threads),
            OSSL_PARAM_construct_end(),
        };
        const bool ok = context && EVP_KDF_derive(context, out.data(), out.size(), params) == 1;
        EVP_KDF_CTX_free(context);
        EVP_KDF_free(algorithm);
        return ok;
    }
    if (kdf == "scrypt")
        return EVP_PBE_scrypt(password.data(), password.size(), static_cast<const unsigned char*>(salt), saltSize,
            uint64_t(1) << 17, 8, 1, 256 * 1024 * 1024, out.data(), out.size()) == 1;
    return false;
}

// The vault record as stored, and storing it (the key store has no update:
// remove, add, and put the old one back when adding fails).
status_t ReadRecord(BMessage& record)
{
    WatchedKeyStore store;
    BKey key;
    const status_t status = store.GetKey(kKeyring, B_KEY_TYPE_GENERIC, kVaultKey, key);
    if (status != B_OK) return status;
    if (!key.Data()) return B_BAD_DATA;
    BMemoryIO input(key.Data(), key.DataLength());
    return record.Unflatten(&input);
}

status_t WriteRecord(const BMessage& record)
{
    BMallocIO flat;
    if (record.Flatten(&flat) != B_OK) return B_NO_MEMORY;
    BKey key(B_KEY_PURPOSE_GENERIC, kVaultKey, nullptr, static_cast<const uint8*>(flat.Buffer()), flat.BufferLength());
    OPENSSL_cleanse(const_cast<void*>(flat.Buffer()), flat.BufferLength());
    WatchedKeyStore store;
    store.AddKeyring(kKeyring);
    BKey old;
    const bool had = store.GetKey(kKeyring, B_KEY_TYPE_GENERIC, kVaultKey, old) == B_OK;
    if (had) store.RemoveKey(kKeyring, old);
    const status_t status = store.AddKey(kKeyring, key);
    if (status != B_OK && had) store.AddKey(kKeyring, old);
    return status;
}

// Whether older versions left secrets in the clear in any of Summit's
// keyrings (then the vault is made and they are sealed at once).
bool AnyStoredSecrets()
{
    WatchedKeyStore store;
    uint32 cookie = 0;
    BPasswordKey password;
    if (store.GetNextKey(kKeyring, B_KEY_TYPE_PASSWORD, B_KEY_PURPOSE_WEB, cookie, password) == B_OK) return true;
    for (const char* keyring : { KeyringName("Summit cards"), KeyringName("Summit passkeys") }) {
        BKey key;
        cookie = 0;
        if (store.GetNextKey(keyring, B_KEY_TYPE_GENERIC, B_KEY_PURPOSE_WEB, cookie, key) == B_OK) return true;
    }
    return false;
}

// With gLock held.
void LoadLocked()
{
    BMessage record;
    const status_t status = ReadRecord(record);
    if (status == B_OK) {
        const void* data = nullptr;
        ssize_t size = 0;
        if (record.FindData("key", B_RAW_TYPE, &data, &size) != B_OK) {
            gState = State::Failed;
            return;
        }
        if (std::string(record.GetString("kdf", "none")) == "none") {
            if (size != kKeySize) {
                gState = State::Failed;
                return;
            }
            memcpy(gKey.data(), data, kKeySize);
            record.RemoveName("key");
            gState = State::Open;
        } else
            gState = State::Locked;
        gRecord = record;
        return;
    }
    // No keyring (B_BAD_VALUE) or no vault key in it: none yet. Anything else
    // (the user refused, the server did not answer) is not "none": a vault
    // made then would replace the real one.
    gState = status == B_ENTRY_NOT_FOUND || status == B_BAD_VALUE ? State::Empty : State::Failed;
}

// With gLock held: a new random data key, stored as it is.
bool CreateLocked()
{
    // Never over one that exists.
    BMessage existing;
    if (const status_t status = ReadRecord(existing); status != B_ENTRY_NOT_FOUND && status != B_BAD_VALUE) {
        LoadLocked();
        return false;
    }
    Key key;
    if (RAND_bytes(key.data(), key.size()) != 1) return false;
    BMessage record;
    record.AddInt32("version", 1);
    record.AddString("kdf", "none");
    record.AddData("key", B_RAW_TYPE, key.data(), key.size());
    const status_t status = WriteRecord(record);
    record.MakeEmpty();
    if (status != B_OK) {
        OPENSSL_cleanse(key.data(), key.size());
        std::fprintf(stderr, "Summit: the password vault could not be stored: %s\n", strerror(status));
        return false;
    }
    gKey = key;
    OPENSSL_cleanse(key.data(), key.size());
    gRecord = BMessage();
    gRecord.AddString("kdf", "none");
    gState = State::Open;
    return true;
}

// The data key, made when there is none yet. False when locked or failed.
bool EnsureKey(Key& key)
{
    std::lock_guard guard(gLock);
    if (gState == State::Unknown || gState == State::Failed) LoadLocked();
    if (gState == State::Empty) CreateLocked();
    if (gState != State::Open) return false;
    key = gKey;
    return true;
}

// Seals what older versions saved in the clear. Outside gLock: the stores
// call Seal.
void SealLegacy()
{
    const size_t sealed = PasswordStore::SealLegacy() + CardStore::SealLegacy() + PasskeyStore::SealLegacy();
    if (sealed) std::fprintf(stderr, "Summit: %zu saved secret%s encrypted\n", sealed, sealed == 1 ? "" : "s");
}

#ifdef B_WEBKIT_HAS_SECRET_SEALER
bool EngineSealer(bool seal, const void* data, size_t size, const char* context, std::vector<uint8_t>& output)
{
    std::string_view input(static_cast<const char*>(data), size);
    std::string result;
    if (seal) result = Seal(input, context);
    else if (!Open(input, context, result)) return false;
    if (result.empty()) return false;
    output.assign(result.begin(), result.end());
    OPENSSL_cleanse(result.data(), result.size());
    return true;
}
#endif
}

void InstallEngineSealer()
{
#ifdef B_WEBKIT_HAS_SECRET_SEALER
    BWebKitSetSecretSealer(EngineSealer);
#endif
}

void Start()
{
    std::thread([] {
        bool open = false;
        {
            std::lock_guard guard(gLock);
            if (gState == State::Unknown) LoadLocked();
            // Secrets from older versions: the vault is made for them now.
            if (gState == State::Empty && AnyStoredSecrets()) CreateLocked();
            open = gState == State::Open;
        }
        if (open) SealLegacy();
    }).detach();
}

bool Locked()
{
    std::lock_guard guard(gLock);
    return gState == State::Locked;
}

bool HasPrimaryPassword()
{
    std::lock_guard guard(gLock);
    return (gState == State::Open || gState == State::Locked) && std::string(gRecord.GetString("kdf", "none")) != "none";
}

bool Unlock(const std::string& password)
{
    BMessage record;
    {
        std::lock_guard guard(gLock);
        if (gState == State::Unknown) LoadLocked();
        if (gState != State::Open && gState != State::Locked) return false;
        record = gRecord;
    }
    const void* wrapped = nullptr;
    ssize_t size = 0;
    Key wrapping;
    if (record.FindData("key", B_RAW_TYPE, &wrapped, &size) != B_OK || !Derive(password, record, wrapping)) return false;
    std::string key;
    const bool ok = OpenWith(wrapping, std::string_view(static_cast<const char*>(wrapped), size), kWrapContext, key) && key.size() == kKeySize;
    OPENSSL_cleanse(wrapping.data(), wrapping.size());
    if (!ok) return false;
    bool wasLocked = false;
    {
        std::lock_guard guard(gLock);
        wasLocked = gState == State::Locked;
        memcpy(gKey.data(), key.data(), kKeySize);
        gState = State::Open;
        gConfirmed = system_time();
    }
    OPENSSL_cleanse(key.data(), key.size());
    if (wasLocked) std::thread(SealLegacy).detach();
    if (wasLocked && gUnlocked) gUnlocked();
    return true;
}

void OnUnlock(std::function<void()> unlocked)
{
    gUnlocked = std::move(unlocked);
}

std::string SetPrimaryPassword(const std::string& password)
{
    Key key;
    if (!EnsureKey(key)) return Locked() ? "Unlock the passwords first." : "The key store could not be used.";
    BMessage record;
    record.AddInt32("version", 1);
    if (password.empty()) {
        record.AddString("kdf", "none");
        record.AddData("key", B_RAW_TYPE, key.data(), key.size());
    } else {
        std::array<uint8_t, 16> salt;
        if (RAND_bytes(salt.data(), salt.size()) != 1) return "No random numbers.";
        EVP_KDF* argon = EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr);
        record.AddString("kdf", argon ? "argon2id" : "scrypt");
        EVP_KDF_free(argon);
        record.AddData("salt", B_RAW_TYPE, salt.data(), salt.size());
        record.AddUInt32("passes", 3);
        record.AddUInt32("memory", 65536);
        Key wrapping;
        if (!Derive(password, record, wrapping)) return "The primary password could not be used.";
        const std::string wrapped = SealWith(wrapping, std::string_view(reinterpret_cast<const char*>(key.data()), key.size()), kWrapContext);
        OPENSSL_cleanse(wrapping.data(), wrapping.size());
        if (wrapped.empty()) return "The data key could not be encrypted.";
        record.AddData("key", B_RAW_TYPE, wrapped.data(), wrapped.size());
    }
    OPENSSL_cleanse(key.data(), key.size());
    std::lock_guard guard(gLock);
    const status_t status = WriteRecord(record);
    if (status != B_OK) return std::string("The key store refused it: ") + strerror(status);
    // What stays in memory: the parameters and the wrapped key, never a raw one.
    gRecord = record;
    if (password.empty()) gRecord.RemoveName("key");
    gConfirmed = system_time();
    return {};
}

std::string Seal(std::string_view secret, std::string_view context)
{
    Key key;
    if (!EnsureKey(key)) return {};
    const std::string sealed = SealWith(key, secret, context);
    OPENSSL_cleanse(key.data(), key.size());
    return sealed.empty() ? std::string() : std::string(kPrefix) + Base64(sealed);
}

bool IsSealed(std::string_view value)
{
    return value.starts_with(kPrefix);
}

bool Open(std::string_view sealed, std::string_view context, std::string& secret)
{
    if (!IsSealed(sealed)) return false;
    std::string raw;
    if (!Unbase64(sealed.substr(kPrefix.size()), raw)) return false;
    Key key;
    if (!EnsureKey(key)) return false;
    const bool ok = OpenWith(key, raw, context, secret);
    OPENSSL_cleanse(key.data(), key.size());
    return ok;
}

bool RecentlyConfirmed()
{
    std::lock_guard guard(gLock);
    return gConfirmed && system_time() - gConfirmed < kConfirmedFor;
}

void NoteConfirmed()
{
    std::lock_guard guard(gLock);
    gConfirmed = system_time();
}

namespace {
constexpr uint32 kOK = 'vlok', kCancel = 'vlcn', kArm = 'vlar', kSave = 'vlsv', kRemove = 'vlrm';
// Input that lands on a prompt in its first moments was meant for the page
// (#433): its buttons wait this long after it is shown or activated.
constexpr bigtime_t kInputDelay = 700000;

BStringView* Note(const char* name, const std::string& text)
{
    auto* note = new BStringView(name, text.c_str());
    note->SetHighUIColor(B_PANEL_TEXT_COLOR, B_DARKEN_2_TINT);
    return note;
}

// Asks for the user: the fingerprint reader, or the primary password; the
// primary password always when the vault is locked.
std::function<std::string()> gKeepPassword; // set once, at the start

class AllowPrompt final : public BWindow {
public:
    AllowPrompt(BMessenger target, const BMessage& then, const BMessage& cancel, const std::string& reason, bool password, bool finger)
        : BWindow(BRect(0, 0, 380, 120), "Confirm it is you — Summit", B_TITLED_WINDOW_LOOK, B_FLOATING_ALL_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE),
          fTarget(target), fThen(then), fCancelMessage(cancel), fReason(reason), fFinger(finger)
    {
        auto* heading = new BStringView("allow-heading", ("Summit wants to " + reason + ".").c_str());
        heading->SetFont(be_bold_font);
        fStatus = Note("allow-status", password && finger ? "Touch the fingerprint reader, or enter your primary password."
            : password ? (Locked() ? "Enter your primary password to unlock saved passwords, cards and passkeys."
            : "Enter your primary password.") : "Touch the fingerprint reader.");
        auto layout = BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING).SetInsets(B_USE_WINDOW_SPACING);
        layout.Add(heading).Add(fStatus);
        if (finger) {
            fGlyph = new fingerprint::Glyph(48);
            layout.AddGroup(B_HORIZONTAL).AddGlue().Add(fGlyph).AddGlue().End();
        }
        if (password) {
            fPassword = new BTextControl("allow-password", "Primary password:", "", nullptr);
            fPassword->TextView()->HideTyping(true);
            layout.Add(fPassword);
        }
        fOK = new BButton("allow-ok", "OK", new BMessage(kOK));
        fOK->SetEnabled(false);
        if (!password) fOK->Hide();
        layout.AddStrut(B_USE_SMALL_SPACING)
            .AddGroup(B_HORIZONTAL).AddGlue().Add(new BButton("allow-cancel", "Cancel", new BMessage(kCancel))).Add(fOK).End();
        CenterOnScreen();
        if (fPassword) fPassword->MakeFocus(true);
    }

    ~AllowPrompt() override { fingerprint::Cancel(fRequest); }

    void Show() override
    {
        BWindow::Show();
        Lock();
        if (fFinger) {
            fRequest = fingerprint::Verify(BMessenger(this), fReason.c_str(), false, 2 * 60 * 1000000LL);
            if (fRequest >= 0 && fGlyph) fGlyph->SetState(fingerprint::Glyph::State::Waiting);
            if (fRequest < 0) fStatus->SetText("The fingerprint reader cannot be used now.");
        }
        Unlock();
    }

    void WindowActivated(bool active) override
    {
        BWindow::WindowActivated(active);
        // Enabled only after a pause: a key press or click aimed at the page
        // does not answer it.
        fOK->SetEnabled(false);
        if (active) {
            BMessage arm(kArm);
            arm.AddInt32("serial", ++fArmSerial);
            BMessageRunner::StartSending(BMessenger(this), &arm, kInputDelay, 1);
        }
    }

    void MessageReceived(BMessage* message) override
    {
        switch (message->what) {
        case kArm:
            if (message->GetInt32("serial", 0) == fArmSerial && IsActive()) {
                fOK->SetEnabled(true);
                SetDefaultButton(fOK);
            }
            return;
        case kOK: {
            if (!fPassword || !fOK->IsEnabled()) return;
            std::string password = fPassword->Text();
            fPassword->SetText("");
            const bool ok = vault::Unlock(password);
            OPENSSL_cleanse(password.data(), password.size());
            if (!ok) {
                fStatus->SetText("That is not the primary password.");
                return;
            }
            Answer(true);
            return;
        }
        case kCancel:
            Answer(false);
            return;
        case kShowQuestion:
            Activate();
            return;
        case fingerprint::kEvent: {
            if (!fingerprint::FromServer(*message) || message->GetInt32("request", -1) != fRequest) return;
            const int32 event = message->GetInt32("event", 0);
            using GlyphState = fingerprint::Glyph::State;
            if (fGlyph && event == fingerprint::kFingerDown) fGlyph->SetState(GlyphState::FingerDown);
            if (event != fingerprint::kDone) return;
            fRequest = -1;
            if (message->GetInt32("status", B_ERROR) == B_OK) {
                if (fGlyph) fGlyph->SetState(GlyphState::Matched);
                NoteConfirmed();
                Answer(true);
                return;
            }
            if (fGlyph) fGlyph->SetState(GlyphState::Failed);
            fStatus->SetText(fPassword ? "Not recognised: enter your primary password." : "Not recognised. Close this and try again.");
            return;
        }
        default:
            BWindow::MessageReceived(message);
        }
    }

    bool QuitRequested() override
    {
        if (!fAnswered) {
            fAnswered = true;
            if (fCancelMessage.what) fTarget.SendMessage(&fCancelMessage);
        }
        return true;
    }

private:
    void Answer(bool allowed)
    {
        if (fAnswered) return;
        fAnswered = true;
        if (allowed) fTarget.SendMessage(&fThen);
        else if (fCancelMessage.what) fTarget.SendMessage(&fCancelMessage);
        PostMessage(B_QUIT_REQUESTED);
    }

    BMessenger fTarget;
    BMessage fThen, fCancelMessage;
    std::string fReason;
    bool fFinger = false, fAnswered = false;
    int32 fRequest = -1, fArmSerial = 0;
    BStringView* fStatus = nullptr;
    BTextControl* fPassword = nullptr;
    BButton* fOK = nullptr;
    fingerprint::Glyph* fGlyph = nullptr;
};

class PrimaryPasswordWindow final : public BWindow {
public:
    PrimaryPasswordWindow()
        : BWindow(BRect(0, 0, 440, 200), "Primary password — Summit", B_TITLED_WINDOW_LOOK, B_FLOATING_APP_WINDOW_FEEL,
            B_NOT_ZOOMABLE | B_NOT_MINIMIZABLE | B_NOT_RESIZABLE | B_ASYNCHRONOUS_CONTROLS | B_AUTO_UPDATE_SIZE_LIMITS | B_CLOSE_ON_ESCAPE)
    {
        const bool has = HasPrimaryPassword();
        auto field = [](const char* name, const char* label) {
            auto* control = new BTextControl(name, label, "", nullptr);
            control->TextView()->HideTyping(true);
            return control;
        };
        if (has) fCurrent = field("primary-current", "Current:");
        fNew = field("primary-new", "New:");
        fRepeat = field("primary-repeat", "Repeat:");
        fStatus = Note("primary-status", "");
        auto layout = BLayoutBuilder::Group<>(this, B_VERTICAL, B_USE_SMALL_SPACING).SetInsets(B_USE_WINDOW_SPACING);
        layout.Add(Note("primary-1", "A primary password encrypts saved passwords, cards and passkeys with a key"))
            .Add(Note("primary-2", "only it unlocks. Summit asks for it once a session. If you forget it,"))
            .Add(Note("primary-3", "what is saved cannot be read again."));
        if (fCurrent) layout.Add(fCurrent);
        layout.Add(fNew).Add(fRepeat).Add(fStatus)
            .AddGroup(B_HORIZONTAL).Add(fRemoveButton = new BButton("primary-remove", "Remove primary password", new BMessage(kRemove)))
                .AddGlue().Add(new BButton("primary-cancel", "Cancel", new BMessage(B_QUIT_REQUESTED)))
                .Add(fSaveButton = new BButton("primary-save", has ? "Change" : "Set", new BMessage(kSave))).End();
        if (!has) fRemoveButton->Hide();
        SetDefaultButton(fSaveButton);
        CenterOnScreen();
        (fCurrent ? fCurrent : fNew)->MakeFocus(true);
    }

    void MessageReceived(BMessage* message) override
    {
        if (message->what != kSave && message->what != kRemove) {
            BWindow::MessageReceived(message);
            return;
        }
        std::string current = fCurrent ? fCurrent->Text() : "", next = fNew->Text(), repeat = fRepeat->Text();
        auto wipe = [&] {
            for (auto* text : { &current, &next, &repeat }) OPENSSL_cleanse(text->data(), text->size());
            for (auto* control : { fCurrent, fNew, fRepeat }) if (control) control->SetText("");
        };
        if (fCurrent && !vault::Unlock(current)) {
            wipe();
            fStatus->SetText("The current primary password is not right.");
            return;
        }
        if (message->what == kSave && next != repeat) {
            wipe();
            fStatus->SetText("The two new passwords are not the same.");
            return;
        }
        if (message->what == kSave && next.size() < 8) {
            wipe();
            fStatus->SetText("Use at least 8 characters.");
            return;
        }
        if (message->what == kRemove && gKeepPassword) {
            if (const auto why = gKeepPassword(); !why.empty()) {
                wipe();
                fStatus->SetText(why.c_str());
                return;
            }
        }
        const std::string error = SetPrimaryPassword(message->what == kRemove ? std::string() : next);
        wipe();
        if (!error.empty()) {
            fStatus->SetText(error.c_str());
            return;
        }
        PostMessage(B_QUIT_REQUESTED);
    }

private:
    BTextControl *fCurrent = nullptr, *fNew = nullptr, *fRepeat = nullptr;
    BStringView* fStatus = nullptr;
    BButton *fSaveButton = nullptr, *fRemoveButton = nullptr;
};
}

void RunWhenAllowed(BMessenger target, const BMessage& then, const BMessage& cancel, const std::string& reason, bool confirmUser)
{
    const bool locked = Locked();
    const bool primary = HasPrimaryPassword();
    const bool finger = confirmUser && !locked && fingerprint::KnownAvailable();
    if (!locked && (!confirmUser || RecentlyConfirmed() || (!primary && !finger))) {
        BMessage message(then);
        target.SendMessage(&message);
        return;
    }
    // A locked vault needs the password itself; a finger only says it is you.
    (new AllowPrompt(target, then, cancel, reason, locked || (primary && !finger), finger))->Show();
}

BMessenger AskForUser(BMessenger target, const BMessage& then, const std::string& reason)
{
    if (!HasPrimaryPassword()) return {};
    auto* prompt = new AllowPrompt(target, then, BMessage(), reason, true, fingerprint::KnownAvailable());
    BMessenger window(prompt);
    prompt->Show();
    return window;
}

void KeepPasswordFor(std::function<std::string()> why) { gKeepPassword = std::move(why); }

void ShowPrimaryPasswordWindow()
{
    // A locked vault is opened by the window's "Current" field.
    (new PrimaryPasswordWindow())->Show();
}
}
