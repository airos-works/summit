#include "ExtensionAccess.h"
#include "Browser.h"
#include "Containers.h"
#include "Menu.h"
#include "core/ExtensionArchiveInstall.h"
#include "core/PrivacyStats.h"
#include <fstream>
#include <iterator>

// The questions of ExtensionAccess.h, and what they were answered with.
namespace summit::win {
namespace fs = std::filesystem;
using json = nlohmann::json;
namespace {
std::vector<std::string> texts(const json& fields, const char* name)
{
    std::vector<std::string> list;
    if (const auto it = fields.find(name); it != fields.end() && it->is_array())
        for (const auto& one : *it) if (one.is_string()) list.push_back(one.get<std::string>());
    return list;
}
}

ExtensionAccess::ExtensionAccess(Application& app, Call call, const fs::path& folder)
    : fApp(app), fCall(std::move(call)), fFile(folder / "Programs.json")
{
    std::ifstream file(fFile, std::ios::binary);
    const auto saved = json::parse(std::string(std::istreambuf_iterator<char>(file), {}), nullptr, false);
    if (!saved.is_object()) return;
    for (const auto& [extension, programs] : saved.items())
        if (programs.is_object())
            for (const auto& [name, path] : programs.items()) if (path.is_string()) fPrograms[extension][name] = path.get<std::string>();
}

void ExtensionAccess::save() const
{
    std::string error;
    PrivacyStats::SaveText(fFile, json(fPrograms).dump(), error);
}

void ExtensionAccess::answer(const std::string& request, bool allowed)
{
    fCall({ { "op", "respondPermission" }, { "identifier", request }, { "allowed", allowed } }, {});
}

void ExtensionAccess::ask(const json& fields)
{
    const auto request = ExtensionField(fields, "identifier"), extension = ExtensionField(fields, "extension_identifier");
    if (fCancelled.erase(request)) return;
    const auto permissions = texts(fields, "permission"), origins = texts(fields, "origin");
    const bool program = permissions.size() == 3 && permissions[0] == "nativeMessagingHost";
    // The program it was allowed; another file of that name is asked about.
    if (program)
        if (const auto known = fPrograms.find(extension); known != fPrograms.end())
            if (const auto file = known->second.find(permissions[1]); file != known->second.end() && file->second == permissions[2]) return answer(request, true);

    // Not a question for something it cannot have.
    if (!program && withoutWithheld(permissions).size() != permissions.size()) return answer(request, false);

    const auto name = extensionLine(ExtensionField(fields, "extension_name"));
    std::wstring title, text, accept;
    if (program) {
        title = L"Let “" + name + L"” use a program?";
        text = L"It wants to start this program on your computer and exchange messages with it:\n\n" + extensionLine(permissions[2])
            + L"\n\nThe program runs outside Summit, with all your rights. Allow this only if you installed both and expect them to work together.";
        accept = L"Allow";
    } else {
        title = L"Give “" + name + L"” more access?";
        text = L"It asks for this:\n";
        for (const auto& one : permissions) text += L"\n•  " + extensionPermission(one);
        std::set<std::wstring> sites;
        for (const auto& one : origins) sites.insert(extensionSite(one));
        for (const auto& one : sites) text += L"\n•  Read and change data on " + (one == L"All websites" ? L"all websites" : one);
        text += L"\n\nYou can take it back in Extensions, under Access.";
        accept = L"Allow";
    }
    Window* owner = nullptr;
    const auto front = GetForegroundWindow();
    for (const auto& window : fApp.windows)
        if (!window->privateMode && !window->closing && (!owner || window->hwnd == front)) owner = window.get();
    if (!owner) return answer(request, false);
    const std::weak_ptr<bool> alive = fAlive;
    // The question runs a loop of its own, in which the engine can withdraw it.
    const bool allowed = askQuestion(owner->hwnd, title, text, accept, nullptr, nullptr, &fShown[request], true);
    if (alive.expired()) return;
    fShown.erase(request);
    if (fCancelled.erase(request)) return;
    if (allowed && program) {
        fPrograms[extension][permissions[1]] = permissions[2];
        save();
    }
    answer(request, allowed);
}

void ExtensionAccess::cancelled(const std::string& request)
{
    const auto shown = fShown.find(request);
    if (shown == fShown.end()) return;
    fCancelled.insert(request);
    if (shown->second) PostMessageW(shown->second, WM_CLOSE, 0, 0);
}

void ExtensionAccess::forget(const std::string& extension)
{
    if (fPrograms.erase(extension)) save();
}

void ExtensionAccess::list(const std::string& extension, const std::vector<std::string>& installedWith, std::function<void(std::optional<State>)> done)
{
    fCall({ { "op", "setHostAccess" }, { "extension", extension }, { "changes", "{}" } },
        [this, extension, installedWith, done = std::move(done)](const json& reply) {
            const auto state = ExtensionReplySucceeded(reply) ? json::parse(ExtensionField(reply, "json"), nullptr, false) : json();
            if (!state.is_object()) return done(std::nullopt);
            State result;
            auto& items = result.items;
            const auto now = texts(state, "permissions");
            if (state.value("userScriptsRequested", std::ranges::find(installedWith, "userScripts") != installedWith.end()))
                result.userScripts = std::ranges::find(now, "userScripts") != now.end();
            for (const auto& name : now)
                if (name != "userScripts" && std::ranges::find(installedWith, name) == installedWith.end()) items.push_back({ Item::Kind::Permission, name, extensionPermission(name) });
            if (const auto granted = state.find("granted"); granted != state.end() && granted->is_array())
                for (const auto& one : *granted)
                    if (const auto origin = one.is_object() ? one.value("origin", std::string()) : std::string(); !origin.empty())
                        items.push_back({ Item::Kind::Site, origin, L"Site: " + extensionSite(origin) });
            if (const auto known = fPrograms.find(extension); known != fPrograms.end())
                for (const auto& [name, file] : known->second) items.push_back({ Item::Kind::Program, name, L"Program: " + extensionLine(file) });
            done(std::move(result));
        });
}

void ExtensionAccess::setUserScripts(const std::string& extension, bool on, std::function<void(bool)> done)
{
    const auto changes = json { { on ? "grantPermissions" : "revokePermissions", json::array({ "userScripts" }) } };
    fCall({ { "op", "setHostAccess" }, { "extension", extension }, { "changes", changes.dump() } },
        [done = std::move(done)](const json& reply) { if (done) done(ExtensionReplySucceeded(reply)); });
}

void ExtensionAccess::takeBack(const std::string& extension, const Item& item, std::function<void(bool)> done)
{
    if (item.kind == Item::Kind::Program) {
        if (const auto known = fPrograms.find(extension); known != fPrograms.end()) known->second.erase(item.value);
        save();
        return done(true);
    }
    const auto changes = json { { item.kind == Item::Kind::Site ? "revoke" : "revokePermissions", json::array({ item.value }) } };
    fCall({ { "op", "setHostAccess" }, { "extension", extension }, { "changes", changes.dump() } },
        [done = std::move(done)](const json& reply) { done(ExtensionReplySucceeded(reply)); });
}

ExtensionPermissionState extensionPermissionState(const std::string& name)
{
    static const std::set<std::string> works {
        "activeTab", "alarms", "bookmarks", "clipboardRead", "clipboardWrite", "contextMenus", "cookies", "declarativeNetRequest", "declarativeNetRequestFeedback",
        "declarativeNetRequestWithHostAccess", "fontSettings", "history", "idle", "menus", "nativeMessaging", "notifications", "offscreen", "privacy", "scripting", "search", "sidePanel",
        "browsingData", "downloads", "management", "sessions", "storage", "tabGroups", "tabs", "unlimitedStorage", "userScripts", "webNavigation", "webRequest", "webRequestAuthProvider", "webRequestBlocking"
    };
    static const std::set<std::string> withheld { "debugger", "desktopCapture", "geolocation", "proxy", "tabCapture" };
    if (works.contains(name) || name.starts_with("data_collection:")) return ExtensionPermissionState::Works;
    // With an engine that has them (#1032).
    if (name == "contextualIdentities" && Application::shared && Application::shared->containers) return ExtensionPermissionState::Works;
    return withheld.contains(name) ? ExtensionPermissionState::Withheld : ExtensionPermissionState::Missing;
}

std::vector<std::string> withoutWithheld(std::vector<std::string> permissions)
{
    std::erase_if(permissions, [](const auto& name) { return extensionPermissionState(name) == ExtensionPermissionState::Withheld; });
    return permissions;
}
}
