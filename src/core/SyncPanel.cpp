#include "SyncPanel.h"

#include <algorithm>
#include <ctime>
#include <utility>

namespace summit::sync {
namespace {
using K = RowKind;

std::string CategoryID(Category category)
{
    return "data-" + std::to_string(category);
}

uint32_t Categories(const ReadField& read)
{
    uint32_t bits = 0;
    for (const auto& category : kCategories)
        if (read(CategoryID(category.bit)) == "1") bits |= category.bit;
    return bits;
}

std::chrono::minutes Interval(const std::string& value, std::chrono::minutes current)
{
    for (const auto& choice : kIntervals)
        if (value == std::to_string(choice.interval.count())) return choice.interval;
    return current;
}

bool CanKeepDraft(K kind)
{
    return kind == K::Text || kind == K::Choice || kind == K::Interval;
}

std::string LastSync(int64_t when)
{
    const std::time_t t = when;
    struct tm local {};
#ifdef _WIN32
    const bool ok = !localtime_s(&local, &t);
#else
    const bool ok = localtime_r(&t, &local);
#endif
    char label[96];
    if (!when || !ok || !std::strftime(label, sizeof(label), "Last synced %Y-%m-%d at %H:%M", &local))
        return "Waiting for the first sync.";
    return label;
}

const Provider& FindProvider(const std::string& id)
{
    for (const auto& provider : kProviders)
        if (provider.id == id) return provider;
    return kProviders[0];
}
}

void Panel::Choices(std::vector<Row>& rows, const Status& status) const
{
    rows.push_back({K::Heading, {}, "What to sync", {}});
    const auto available = fService->Available();
    for (const auto& category : kCategories) {
        if (category.bit & available)
            rows.push_back({K::Choice, CategoryID(category.bit), category.label, status.categories & category.bit ? "1" : "0"});
    }
    if (available & Tabs) {
        rows.push_back({K::Text, "device", "This device’s name", status.deviceName});
        rows.push_back({K::Note, {}, "Open tabs shares the tabs of ordinary windows under this name and lets your devices send tabs to each other. Private and Tor windows are never included.", {}});
    }
    if (available & (Logins | Passkeys))
        rows.push_back({K::Note, {}, "Saved sign-ins belong to this OS user. Anyone who can open this vault can use the sign-ins you include.", {}});
    if (available & Passkeys)
        rows.push_back({K::Note, {}, "Only new Summit passkeys created while passkey sync is enabled can be backed up.", {}});
    rows.push_back({K::Interval, "interval", "Automatic sync", std::to_string(status.interval.count())});
    for (const auto& choice : kIntervals)
        rows.back().options.push_back({std::to_string(choice.interval.count()), choice.label});
}

void Panel::Storage(std::vector<Row>& rows, const std::string& id) const
{
    const auto& provider = FindProvider(id);
    rows.push_back({K::Heading, {}, provider.name, {}});
    rows.push_back({K::Note, {}, provider.help, {}});
    if (id == "drive") {
        rows.push_back({K::Text, "client", "OAuth client ID (optional)", {}});
        rows.push_back({K::Password, "client-secret", "OAuth client secret (optional)", {}});
    } else {
        if (id != "protondrive") rows.push_back({K::Text, "url", "WebDAV URL", {}});
        rows.push_back({K::Text, "account", id == "protondrive" ? "Proton username or email" : "Storage username", {}});
        rows.push_back({K::Password, "password", id == "protondrive" ? "Proton password" : "Storage password", {}});
        if (id == "protondrive") {
            rows.push_back({K::Password, "mailbox", "Mailbox password (if separate)", {}});
            rows.push_back({K::Password, "code", "Two-factor code (if enabled)", {}});
        }
    }
}

std::vector<Row> Panel::Build(const Status& status) const
{
    std::vector<Row> rows;
    const auto heading = [&](std::string text) { rows.push_back({K::Heading, {}, std::move(text), {}}); };
    const auto note = [&](std::string text) { rows.push_back({K::Note, {}, std::move(text), {}}); };
    const auto button = [&](std::string id, std::string label, bool primary = false) {
        rows.push_back({primary ? K::Primary : K::Button, std::move(id), std::move(label), {}});
    };
    const auto account = [&] {
        rows.push_back({K::Text, "username", "Sync username", {}});
        rows.push_back({K::Password, "phrase", "Sync password", {}});
    };
    if (!fService) {
        heading("Sync unavailable");
        note("Open a writable profile without recovery errors to use sync.");
        return rows;
    }
    if (status.busy) {
        heading("Summit Sync");
        note(status.message);
        button("cancel", "Cancel");
        return rows;
    }
    if (fPage == Page::Disconnect) {
        heading("Disconnect this device?");
        note("Summit will forget the connection and stop syncing. Browser data will stay on this device. The encrypted vault will stay on your drive.");
        button("back", "Cancel");
        button("forget", "Disconnect");
        return rows;
    }
    if (!status.message.empty())
        rows.push_back({status.failed ? K::Problem : K::Note, {}, status.message, {}});
    if (status.locked) {
        heading("Unlock Summit Sync");
        note("Enter the sync details for this profile. Your storage account stays connected.");
        if (fService->KeepsUnlock())
            note("Sync stays unlocked on this device, even after a restart, until you choose Lock.");
        account();
        button("unlock", "Unlock", true);
        button("disconnect", "Disconnect…");
    } else if (status.connected && fPage == Page::Reauthorize) {
        Storage(rows, status.provider);
        button("authorize", status.provider == "drive" ? "Continue to Google" : "Sign in", true);
        button("back", "Back");
    } else if (status.connected) {
        heading(status.username + " · " + FindProvider(status.provider).name);
        note(LastSync(status.lastSync));
        if (status.paused) note("Automatic sync is paused on this device.");
        if (!status.passwordConflict.empty()) {
            heading("Choose a saved password");
            note(status.passwordConflict);
            note("The password you keep will replace the other versions on your synced devices. To skip this, turn off password sync below.");
            button("keep-local", "Keep this device’s password");
            if (status.hasSingleAlternative) button("keep-other", "Keep the other password");
            else note("Several versions are on the drive. To keep a different one, open Sync on the device where you saved it.");
        } else if (status.signIn) button("sign-in", "Sign in again…", true);
        else if (!status.paused) button("sync", "Sync now", true);
        button("pause", status.paused ? "Resume sync" : "Pause sync");
        button("lock", "Lock");
        if (fService->KeepsUnlock()) note("Lock asks for the sync password the next time you use Sync on this device.");
        Choices(rows, status);
        button("save", "Apply changes");
        if (!status.signIn) button("sign-in", "Sign in again…");
        button("disconnect", "Disconnect…");
    } else if (fPage == Page::Join || fPage == Page::Create) {
        const bool create = fPage == Page::Create;
        heading(create ? "Create an encrypted vault" : "Join an encrypted vault");
        note(create ? kVaultHelp : "Use the same sync details as on your other device. Selected data will merge in both directions.");
        account();
        if (create) {
            rows.push_back({K::Password, "confirmation", "Repeat sync password", {}});
            note("Use at least 12 characters. Choose a different sync username for each person sharing this drive.");
        }
        Choices(rows, status);
        Storage(rows, fProvider);
        button("connect", fProvider == "drive" ? "Continue to Google" : create ? "Create and sync" : "Join and sync", true);
        button("back", "Back");
    } else {
        heading("Sync with your own storage");
        note("Keep this profile up to date on your devices. Summit encrypts your selected data before it leaves the device.");
        rows.push_back({K::Provider, "provider", "Cloud storage", fProvider});
        for (const auto& provider : kProviders)
            rows.back().options.push_back({provider.id, provider.name});
        note(FindProvider(fProvider).help);
        note("Use a different sync username for each person on a shared drive. Use the same sync username and password only to share all the data in a vault.");
        button("join", "Join an existing vault…", true);
        button("create", "Create a new vault…");
    }
    return rows;
}

bool Panel::Refresh()
{
    const Status status = fService ? fService->GetStatus() : Status{};
    if (status.connected != fLast.connected || status.locked != fLast.locked
        || (fLast.busy && !status.busy && !status.failed)) {
        fPage = Page::Home;
        fDraft.clear();
    }
    fLast = status;
    auto rows = Build(status);
    if (!status.busy) {
        for (auto& row : rows) {
            auto it = fDraft.find(row.id);
            if (it != fDraft.end() && CanKeepDraft(row.kind)) row.value = it->second;
        }
    }
    if (!std::exchange(fSubmitted, false) && rows == fRows) return false;
    fRows = std::move(rows);
    return true;
}

std::string Panel::MenuValue(const std::string& id, size_t index) const
{
    for (const auto& row : fRows)
        if (row.id == id && index < row.options.size()) return row.options[index].id;
    return {};
}

bool Panel::ChangesCategories(const ReadField& read) const
{
    return Categories(read) != fLast.categories;
}

bool Panel::NeedsVerification(const std::string& action, const ReadField& read) const
{
    if (action == "keep-local" || action == "keep-other") return true;
    if (action == "connect" || action == "save")
        return (Categories(read) & (Logins | Passkeys) & ~fLast.categories) != 0;
    return false;
}

void Panel::Press(const std::string& action, const ReadField& read)
{
    // Only commands on the displayed page are meaningful. A delayed
    // consent response must not operate on a different screen.
    if (!fService || std::none_of(fRows.begin(), fRows.end(), [&](const Row& row) {
        return row.id == action && (row.kind == K::Button || row.kind == K::Primary || row.kind == K::Provider);
    })) return;
    const auto status = fService->GetStatus();
    if (status.busy != fLast.busy || status.locked != fLast.locked || status.connected != fLast.connected
        || status.passwordConflict != fLast.passwordConflict) return;
    fDraft.clear();
    if (action == "unlock" || action == "connect" || action == "authorize") {
        // Preserve setup fields only in this open dialog. Never retain
        // secrets or an address containing credentials or a query string.
        for (const auto& row : fRows) {
            if (!CanKeepDraft(row.kind)) continue;
            auto value = read(row.id);
            if (row.kind == K::Interval) value = std::to_string(Interval(value, status.interval).count());
            if (row.id == "url" && value.find_first_of("@?#") != value.npos) continue;
            fDraft.emplace(row.id, std::move(value));
        }
        fSubmitted = true;
    }
    if (action == "back") fPage = Page::Home;
    else if (action == "provider") fProvider = FindProvider(read("provider")).id;
    else if (action == "create") fPage = Page::Create;
    else if (action == "join") fPage = Page::Join;
    else if (action == "sign-in") fPage = Page::Reauthorize;
    else if (action == "disconnect") fPage = Page::Disconnect;
    else if (action == "forget") fService->Disconnect();
    else if (action == "cancel") fService->Cancel();
    else if (action == "unlock") fService->Unlock(read("username"), read("phrase"));
    else if (action == "save") fService->Configure(Categories(read), Interval(read("interval"), status.interval), read("device"));
    else if (action == "sync") fService->SyncNow();
    else if (action == "keep-local" || action == "keep-other") fService->ResolvePassword(action == "keep-local");
    else if (action == "lock") fService->Lock();
    else if (action == "pause") fService->Pause(!status.paused);
    else if (action == "connect" || action == "authorize") {
        Setup setup;
        auto& storage = setup.storage;
        storage.provider = status.connected ? status.provider : fProvider;
        storage.url = read("url");
        storage.account = read("account");
        storage.password = read("password");
        storage.mailbox = read("mailbox");
        storage.code = read("code");
        storage.clientID = read("client");
        storage.clientSecret = read("client-secret");
        if (action == "authorize") {
            fService->Reauthorize(std::move(storage));
            return;
        }
        setup.username = read("username");
        setup.passphrase = read("phrase");
        setup.confirmation = read("confirmation");
        setup.create = fPage == Page::Create;
        setup.categories = Categories(read);
        setup.interval = Interval(read("interval"), status.interval);
        setup.deviceName = read("device");
        fService->Connect(std::move(setup));
    }
}
} // namespace summit::sync
