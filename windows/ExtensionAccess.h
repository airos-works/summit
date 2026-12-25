#pragma once

#include "Browser.h"
#include <map>
#include <nlohmann/json.hpp>
#include <set>

namespace summit::win {
// What an extension gets beyond what it was installed with (#946): the access
// it asks for as it runs, and the programs of this computer it talks to
// (native messaging). Both are asked about once and can be taken back in
// Extensions, Access.
class ExtensionAccess {
public:
    using Reply = std::function<void(const nlohmann::json&)>;
    using Call = std::function<nlohmann::json(nlohmann::json, Reply)>;
    ExtensionAccess(Application&, Call, const std::filesystem::path& folder);

    void ask(const nlohmann::json& fields); // the engine's request
    void cancelled(const std::string& request); // it needs no answer any more
    void forget(const std::string& extension);

    // What the extension has now, for the list to take it back from.
    struct Item {
        enum class Kind { Permission, Site, Program } kind;
        std::string value;
        std::wstring text;
    };
    struct State {
        std::vector<Item> items;
        std::optional<bool> userScripts; // whether they run, when it asked for that
    };
    void list(const std::string& extension, const std::vector<std::string>& installedWith, std::function<void(std::optional<State>)> done);
    // User scripts are off until the person turns them on (#446).
    void setUserScripts(const std::string& extension, bool on, std::function<void(bool)> done = {});
    void takeBack(const std::string& extension, const Item&, std::function<void(bool)> done);

private:
    void answer(const std::string& request, bool allowed);
    void save() const;
    Application& fApp;
    Call fCall;
    std::filesystem::path fFile;
    std::map<std::string, std::map<std::string, std::string>> fPrograms; // extension, name, file
    std::map<std::string, HWND> fShown; // questions that are open
    std::set<std::string> fCancelled;
    std::shared_ptr<bool> fAlive = std::make_shared<bool>(true);
};
// One line of an extension's own text.
std::wstring extensionLine(const std::string&);
std::wstring extensionSite(const std::string& pattern);
std::wstring extensionPermission(const std::string& name);
// Whether Summit for Windows has what a permission stands for. Missing: the
// extension runs, and what it asks for with it is answered with an error.
// Withheld: it is not given, as the engine would do it without asking anybody.
enum class ExtensionPermissionState { Works, Missing, Withheld };
ExtensionPermissionState extensionPermissionState(const std::string& name);
std::vector<std::string> withoutWithheld(std::vector<std::string> permissions);
}
