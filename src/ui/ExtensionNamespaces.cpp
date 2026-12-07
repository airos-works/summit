#if SUMMIT_MODERN_WEBKIT
// The namespaces of #393-#395 the browser answers for extensions
// (B_WEBKIT_BROWSER_NAMESPACE): readingList on the Reading List, power on
// the screen's keep-awake, system.* from Haiku, fontSettings and
// browserSettings on the page settings Summit has, contentSettings on its
// per-site permissions. What an extension set is kept in
// extension-settings.json beside the profile, with the extension that set it.
#include "ExtensionNamespaces.h"
#include "Messages.h"
#include "SharedProfile.h"
#include "core/ExtensionBrowserData.h"
#include "core/ReadingList.h"
#include <Accelerant.h>
#include <Application.h>
#include <Directory.h>
#include <Entry.h>
#include <Font.h>
#include <InterfaceDefs.h>
#include <OS.h>
#include <Path.h>
#include <Screen.h>
#include <Volume.h>
#include <VolumeRoster.h>
#include <WindowScreen.h>
#include <WebKit/WebKitContext.h>
#include <fs_info.h>
#include <fs_volume.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#if defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

namespace summit {
namespace {

using json = nlohmann::json;

// The fonts extensions chose, for every window's pages (FontSettingsKey()).
std::mutex sFontsLock;
json sFonts = json::object();

// chrome.power: while an extension holds the display awake, the pointer is
// put where it already is every 20 seconds, which input_server counts as
// use of the computer (as for video, BrowserWindow::KeepScreenAwake).
class PowerHold {
public:
    ~PowerHold()
    {
        {
            std::lock_guard lock(fLock);
            fQuit = true;
        }
        fWake.notify_all();
        if (fThread.joinable()) fThread.join();
    }
    void Set(const std::string& extension, const std::string& level)
    {
        std::lock_guard lock(fLock);
        if (level.empty()) fHolds.erase(extension);
        else fHolds[extension] = level;
        if (!fThread.joinable() && Display()) fThread = std::thread([this] { Run(); });
        fWake.notify_all();
    }
    bool Display() const
    {
        return std::any_of(fHolds.begin(), fHolds.end(), [](const auto& hold) { return hold.second == "display"; });
    }

private:
    void Run()
    {
        std::unique_lock lock(fLock);
        while (!fQuit) {
            fWake.wait_for(lock, std::chrono::seconds(20));
            if (fQuit || !Display()) continue;
            BPoint where;
            uint32 buttons = 0;
            if (get_mouse(&where, &buttons) != B_OK || buttons) continue;
            set_mouse_position(static_cast<int32>(where.x), static_cast<int32>(where.y));
            if (const char* trace = std::getenv("SUMMIT_KEEP_AWAKE_TRACE"); trace && !std::strcmp(trace, "1"))
                std::fprintf(stderr, "Summit keep awake: extension hold, pointer kept at %.0f,%.0f\n", where.x, where.y);
        }
    }
    std::mutex fLock;
    std::condition_variable fWake;
    std::map<std::string, std::string> fHolds;
    std::thread fThread;
    bool fQuit = false;
};

class AppProfileStore final : public ProfileStore {
public:
    explicit AppProfileStore(SharedProfile& shared) : fShared(shared) {}
    void Read(const std::function<void(const Profile&)>& function) const override
    {
        fShared.Read([&](const Profile& profile) { function(profile); return 0; });
    }
    void Change(Kind kind, const std::function<bool(Profile&)>& function) override
    {
        fShared.Change([&](Profile& profile) -> uint32 {
            const uint32 changed = kind == Kind::History ? SharedProfile::kHistoryChanged
                : kind == Kind::ReadingList ? SharedProfile::kReadingListChanged : SharedProfile::kBookmarksChanged;
            return function(profile) ? changed : 0;
        });
    }
    void ClearHistory() override { fShared.ClearHistory(BMessenger()); }

private:
    SharedProfile& fShared;
};

std::vector<std::string> FontFamilies()
{
    std::set<std::string> families;
    for (int32 i = 0, count = count_font_families(); i < count; ++i) {
        font_family family;
        uint32 flags = 0;
        if (get_font_family(i, &family, &flags) == B_OK && family[0]) families.insert(family);
    }
    return {families.begin(), families.end()};
}

// fontSettings' generic families: the page setting each maps to, and the
// engine's default (WebPreferences on Haiku). cursive, fantasy and math have
// no setting here.
struct GenericFamily {
    const char* name;
    const char* field;
    const char* fallback;
};
constexpr GenericFamily kGenericFamilies[] = {
    {"standard", "standardFont", "serif"}, {"serif", "serifFont", "serif"}, {"sansserif", "sansSerifFont", "sans-serif"},
    {"fixed", "fixedFont", "monospace"}, {"cursive", nullptr, "cursive"}, {"fantasy", nullptr, "fantasy"}, {"math", nullptr, "math"},
};

// Font sizes: the setting, its page field, the engine's default and Chrome's range.
struct FontSize {
    const char* name;
    const char* field;
    int fallback, minimum, maximum;
    const char* event;
};
constexpr FontSize kFontSizes[] = {
    {"DefaultFontSize", "standardFontSize", 16, 6, 72, "fontSettings.onDefaultFontSizeChanged"},
    {"DefaultFixedFontSize", "fixedFontSize", 13, 6, 72, "fontSettings.onDefaultFixedFontSizeChanged"},
    {"MinimumFontSize", "minimumFontSize", 0, 0, 24, "fontSettings.onMinimumFontSizeChanged"},
};

// Chrome's content settings Summit has a per-site choice for: its
// permission name (Preferences › Site Permissions, the shield panel's
// JavaScript), what an unlisted site gets, and the values Chrome allows.
struct ContentSetting {
    const char* name;
    const char* permission;
    const char* fallback;
    bool ask;
};
constexpr ContentSetting kContentSettings[] = {
    {"javascript", "javascript", "allow", false}, {"popups", "popups", "block", false},
    {"notifications", "notifications", "ask", true}, {"location", "geolocation", "ask", true},
    {"camera", "camera", "ask", true}, {"microphone", "microphone", "ask", true},
};
const ContentSetting* FindContentSetting(const std::string& name)
{
    for (const auto& setting : kContentSettings)
        if (name == setting.name) return &setting;
    return nullptr;
}

// The origins a content settings pattern names: "https://host/*" (any
// path), "*://host/*" for http and https. Summit keeps choices per site,
// so wildcard hosts and <all_urls> are not supported.
std::vector<std::string> PatternOrigins(const std::string& pattern, std::string& error)
{
    const size_t scheme = pattern.find("://");
    if (pattern == "<all_urls>" || scheme == std::string::npos) {
        error = "Summit keeps site settings per site: give a pattern such as https://example.com/*.";
        return {};
    }
    const std::string schemeName = pattern.substr(0, scheme);
    const size_t slash = pattern.find('/', scheme + 3);
    std::string host = pattern.substr(scheme + 3, slash == std::string::npos ? std::string::npos : slash - scheme - 3);
    if (host.empty() || host.find('*') != std::string::npos || host.find_first_of("?#@ \\") != std::string::npos) {
        error = "Summit keeps site settings per site: patterns with wildcards in the host are not supported.";
        return {};
    }
    if (slash != std::string::npos && pattern.substr(slash) != "/*" && pattern.substr(slash) != "/") {
        error = "Summit keeps site settings per site: the path must be /*.";
        return {};
    }
    std::vector<std::string> origins;
    if (schemeName == "*" || schemeName == "https") origins.push_back("https://" + host);
    if (schemeName == "*" || schemeName == "http") origins.push_back("http://" + host);
    if (origins.empty()) error = "Only http and https sites have settings.";
    return origins;
}

std::string OriginOf(const std::string& url)
{
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    const size_t end = url.find_first_of("/?#", scheme + 3);
    std::string origin = url.substr(0, end);
    std::transform(origin.begin(), origin.end(), origin.begin(), [](unsigned char c) { return std::tolower(c); });
    return origin.rfind("http://", 0) == 0 || origin.rfind("https://", 0) == 0 ? origin : std::string();
}

std::string ModelName()
{
#if defined(__x86_64__) || defined(__i386__)
    unsigned int registers[12] = {};
    unsigned int maximum = 0, ignored = 0;
    __get_cpuid(0x80000000, &maximum, &ignored, &ignored, &ignored);
    if (maximum >= 0x80000004) {
        for (unsigned int leaf = 0; leaf < 3; ++leaf)
            __get_cpuid(0x80000002 + leaf, &registers[leaf * 4], &registers[leaf * 4 + 1], &registers[leaf * 4 + 2], &registers[leaf * 4 + 3]);
        std::string name(reinterpret_cast<const char*>(registers), sizeof registers);
        name.erase(std::find(name.begin(), name.end(), '\0'), name.end());
        const size_t start = name.find_first_not_of(' ');
        return start == std::string::npos ? std::string() : name.substr(start);
    }
#endif
    return {};
}

const char* ArchName()
{
#if defined(__x86_64__)
    return "x86_64";
#elif defined(__aarch64__)
    return "arm64";
#elif defined(__riscv)
    return "riscv64";
#else
    return "unknown";
#endif
}

// system.storage's StorageUnitInfo for the disks a user would name: not
// the system's virtual file systems.
std::vector<json> StorageUnits(const std::string& onlyID = {})
{
    std::vector<json> units;
    BVolumeRoster roster;
    BVolume volume;
    while (roster.GetNextVolume(&volume) == B_OK) {
        fs_info info;
        if (fs_stat_dev(volume.Device(), &info) != B_OK || !volume.IsPersistent() || volume.Capacity() <= 0) continue;
        const std::string fs = info.fsh_name;
        if (fs == "packagefs" || fs == "rootfs" || fs == "devfs" || fs == "pipefs") continue;
        const std::string id = std::to_string(static_cast<long long>(volume.Device()));
        if (!onlyID.empty() && id != onlyID) continue;
        char name[B_FILE_NAME_LENGTH] = {};
        volume.GetName(name);
        units.push_back({{"id", id}, {"name", name}, {"type", volume.IsRemovable() ? "removable" : "fixed"},
            {"capacity", static_cast<double>(volume.Capacity())}, {"availableCapacity", static_cast<double>(volume.FreeBytes())}});
    }
    return units;
}

} // namespace

struct ExtensionNamespaces::State {
    std::filesystem::path path;
    json settings = json::object();
    PowerHold power;
    ReadingListChangeReporter readingList;
    std::mutex readingListLock;
};

ExtensionNamespaces::ExtensionNamespaces(std::shared_ptr<SharedProfile> shared, std::shared_ptr<BWebKitContext> context,
    SitePermissionChange sitePermission)
    : fShared(std::move(shared)), fContext(context), fSitePermission(std::move(sitePermission)), fState(std::make_unique<State>())
{
    fState->path = fShared->Path().parent_path() / "extension-settings.json";
    std::ifstream file(fState->path);
    if (file) {
        auto saved = json::parse(file, nullptr, false);
        if (!saved.is_discarded() && saved.is_object()) fState->settings = std::move(saved);
    }
    for (const char* key : {"fonts", "browserSettings", "contentSettings"})
        if (!fState->settings[key].is_object()) fState->settings[key] = json::object();
    {
        std::lock_guard lock(sFontsLock);
        sFonts = fState->settings["fonts"];
    }
    // The Reading List as it is now: later changes are events.
    ReadingListChanged();
}

ExtensionNamespaces::~ExtensionNamespaces() = default;

void ExtensionNamespaces::ExtensionUninstalled(const std::string& identifier)
{
    // Use the same clear operations as the APIs so open pages, preferences
    // and surviving listeners all observe the restored values.
    const auto owns = [&](const json& settings, const char* name) {
        auto entry = settings.find(name);
        return entry != settings.end() && entry->is_object() && entry->value("controller", std::string()) == identifier;
    };
    const auto& fonts = fState->settings["fonts"];
    for (const auto& family : kGenericFamilies) {
        if (owns(fonts, family.name))
            FontSettings("clearFont", json { { "genericFamily", family.name } }.dump(), identifier);
    }
    for (const auto& size : kFontSizes) {
        if (owns(fonts, size.name))
            FontSettings(std::string("clear") + size.name, "{}", identifier);
    }
    for (const char* name : { "zoomFullPage", "overrideDocumentColors" }) {
        if (owns(fState->settings["browserSettings"], name))
            BrowserSettings("clear", json { { "setting", name } }.dump(), identifier);
    }
}

void ExtensionNamespaces::SaveSettings()
{
    const auto temporary = fState->path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        file << fState->settings.dump(1);
        if (!file) return;
    }
    std::rename(temporary.c_str(), fState->path.c_str());
}

void ExtensionNamespaces::Notify(const std::string& event, const std::string& data)
{
    if (auto context = fContext.lock()) context->NotifyExtensionEvent(event.c_str(), data.c_str());
}

void ExtensionNamespaces::Command(const BMessage& message, uint64 identifier)
{
    const std::string space = message.GetString("namespace", ""), method = message.GetString("method", "");
    const std::string arguments = message.GetString("arguments", "{}"), extension = message.GetString("extension", "");
    Answer answer;
    if (space == "readingList") answer = ReadingList(method, arguments);
    else if (space == "power") answer = Power(method, arguments, extension);
    else if (space == "system") answer = System(method, arguments);
    else if (space == "fontSettings") answer = FontSettings(method, arguments, extension);
    else if (space == "browserSettings") answer = BrowserSettings(method, arguments, extension);
    else if (space == "contentSettings") answer = ContentSettings(method, arguments, extension);
    else answer = {B_NOT_SUPPORTED, "null", "Summit does not support this API."};
    auto context = fContext.lock();
    if (!context) return;
    context->RespondToBrowserCommandWithData(identifier, answer.status, answer.data.c_str(),
        answer.error.empty() ? nullptr : answer.error.c_str());
}

// readingList (#394).
ExtensionNamespaces::Answer ExtensionNamespaces::ReadingList(const std::string& method, const std::string& arguments)
{
    AppProfileStore store(*fShared);
    auto result = ExtensionReadingListCommand(store, method, arguments, std::time(nullptr));
    // Offline copies of removed pages (BrowserWindow::ReadingListDirectory).
    for (const auto& id : result.removed)
        if (IsReadingListID(id)) std::remove((fShared->Path().parent_path() / "ReadingList" / ReadingListArchiveName(id)).c_str());
    // The events before the answer, as Chrome sends them.
    ReadingListChanged();
    const auto& data = result.answer;
    if (data.status == BrowserDataAnswer::Status::Ok) return {B_OK, data.data, {}};
    if (data.status == BrowserDataAnswer::Status::NotSupported) return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
    return {B_BAD_VALUE, "null", data.error.empty() ? "Invalid arguments." : data.error};
}

void ExtensionNamespaces::ReadingListChanged()
{
    std::vector<std::pair<std::string, json>> events;
    {
        std::lock_guard lock(fState->readingListLock);
        events = fShared->Read([&](const Profile& profile) { return fState->readingList.Changes(profile.readingList); });
    }
    for (const auto& [kind, entry] : events) {
        const std::string event = kind == "added" ? "readingList.onEntryAdded" : kind == "removed" ? "readingList.onEntryRemoved" : "readingList.onEntryUpdated";
        Notify(event, json::array({entry}).dump());
    }
}

// power (#394): "display" keeps the screen on; "system" needs nothing on
// Haiku, which does not suspend by itself.
ExtensionNamespaces::Answer ExtensionNamespaces::Power(const std::string& method, const std::string& arguments, const std::string& extension)
{
    const auto parsed = json::parse(arguments, nullptr, false);
    if (method == "requestKeepAwake") {
        const std::string level = parsed.is_object() ? parsed.value("level", std::string()) : std::string();
        if (level != "system" && level != "display") return {B_BAD_VALUE, "null", "Invalid level."};
        fState->power.Set(extension, level);
        return {};
    }
    if (method == "releaseKeepAwake") {
        fState->power.Set(extension, {});
        return {};
    }
    return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
}

// Chrome's names for the processor features system.cpu reports.
static json CpuFeatures()
{
    auto features = json::array();
#if defined(__x86_64__) || defined(__i386__)
    __builtin_cpu_init();
    if (__builtin_cpu_supports("mmx")) features.push_back("mmx");
    if (__builtin_cpu_supports("sse")) features.push_back("sse");
    if (__builtin_cpu_supports("sse2")) features.push_back("sse2");
    if (__builtin_cpu_supports("sse3")) features.push_back("sse3");
    if (__builtin_cpu_supports("ssse3")) features.push_back("ssse3");
    if (__builtin_cpu_supports("sse4.1")) features.push_back("sse4_1");
    if (__builtin_cpu_supports("sse4.2")) features.push_back("sse4_2");
    if (__builtin_cpu_supports("avx")) features.push_back("avx");
#elif defined(__aarch64__)
    features.push_back("neon");
#endif
    return features;
}

// system.cpu, system.memory, system.storage, system.display (#394).
ExtensionNamespaces::Answer ExtensionNamespaces::System(const std::string& method, const std::string& arguments)
{
    const auto parsed = json::parse(arguments, nullptr, false);
    const std::string id = parsed.is_object() ? parsed.value("id", std::string()) : std::string();
    if (method == "cpu.getInfo") {
        system_info info;
        if (get_system_info(&info) != B_OK) return {B_ERROR, "null", "The processor information is not available."};
        std::vector<cpu_info> cpus(info.cpu_count);
        get_cpu_info(0, info.cpu_count, cpus.data());
        // Haiku counts each processor's busy time; the rest of the time since boot is idle.
        const double uptime = static_cast<double>(system_time()) / 1000.0;
        auto processors = json::array();
        for (const auto& cpu : cpus) {
            const double busy = static_cast<double>(cpu.active_time) / 1000.0;
            processors.push_back({{"usage", {{"user", busy}, {"kernel", 0}, {"idle", std::max(0.0, uptime - busy)}, {"total", std::max(uptime, busy)}}}});
        }
        json answer = {{"numOfProcessors", info.cpu_count}, {"archName", ArchName()}, {"modelName", ModelName()},
            {"features", CpuFeatures()}, {"processors", processors}, {"temperatures", json::array()}};
        return {B_OK, answer.dump(), {}};
    }
    if (method == "memory.getInfo") {
        system_info info;
        if (get_system_info(&info) != B_OK) return {B_ERROR, "null", "The memory information is not available."};
        const double page = B_PAGE_SIZE;
        json answer = {{"capacity", static_cast<double>(info.max_pages) * page},
            {"availableCapacity", static_cast<double>(info.max_pages - info.used_pages) * page}};
        return {B_OK, answer.dump(), {}};
    }
    if (method == "storage.getInfo") {
        auto units = json::array();
        for (auto& unit : StorageUnits()) {
            unit.erase("availableCapacity");
            units.push_back(std::move(unit));
        }
        return {B_OK, units.dump(), {}};
    }
    if (method == "storage.getAvailableCapacity") {
        const auto units = StorageUnits(id);
        if (units.empty()) return {B_BAD_VALUE, "null", "No storage unit has that id."};
        return {B_OK, json({{"id", id}, {"availableCapacity", units[0]["availableCapacity"]}}).dump(), {}};
    }
    if (method == "storage.ejectDevice") {
        const auto units = StorageUnits(id);
        if (units.empty()) return {B_OK, "\"no_such_device\"", {}};
        if (units[0]["type"] != "removable") return {B_OK, "\"failure\"", {}};
        BVolume volume(static_cast<dev_t>(std::stoll(id)));
        BDirectory root;
        BEntry entry;
        BPath path;
        if (volume.GetRootDirectory(&root) != B_OK || root.GetEntry(&entry) != B_OK || entry.GetPath(&path) != B_OK)
            return {B_OK, "\"failure\"", {}};
        const status_t status = fs_unmount_volume(path.Path(), 0);
        return {B_OK, status == B_OK ? "\"success\"" : status == B_BUSY ? "\"in_use\"" : "\"failure\"", {}};
    }
    if (method == "display.getInfo") {
        auto displays = json::array();
        BScreen screen(B_MAIN_SCREEN_ID);
        if (screen.IsValid()) {
            const BRect frame = screen.Frame();
            const int width = static_cast<int>(frame.Width() + 1), height = static_cast<int>(frame.Height() + 1);
            display_mode mode;
            double refresh = 60;
            if (screen.GetMode(&mode) == B_OK && mode.timing.h_total && mode.timing.v_total)
                refresh = mode.timing.pixel_clock * 1000.0 / (mode.timing.h_total * mode.timing.v_total);
            const json bounds = {{"left", static_cast<int>(frame.left)}, {"top", static_cast<int>(frame.top)}, {"width", width}, {"height", height}};
            displays.push_back({{"id", "0"}, {"name", "Screen"}, {"mirroringSourceId", ""}, {"mirroringDestinationIds", json::array()},
                {"isPrimary", true}, {"isInternal", false}, {"isEnabled", true}, {"isUnified", false}, {"dpiX", 96}, {"dpiY", 96},
                {"rotation", 0}, {"bounds", bounds}, {"overscan", {{"left", 0}, {"top", 0}, {"right", 0}, {"bottom", 0}}},
                {"workArea", bounds}, {"modes", json::array({{{"width", width}, {"height", height}, {"widthInNativePixels", width},
                    {"heightInNativePixels", height}, {"deviceScaleFactor", 1}, {"refreshRate", refresh}, {"isNative", true}, {"isSelected", true}}})},
                {"hasTouchSupport", false}, {"hasAccelerometerSupport", false}, {"availableDisplayZoomFactors", json::array({1})},
                {"displayZoomFactor", 1}});
        }
        return {B_OK, displays.dump(), {}};
    }
    if (method == "display.getDisplayLayout") return {B_OK, "[]", {}};
    return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
}

// fontSettings (#394): the four families the engine has a setting for, and
// the three sizes; the generic family's script must be Zyyy ("all").
ExtensionNamespaces::Answer ExtensionNamespaces::FontSettings(const std::string& method, const std::string& arguments, const std::string& extension)
{
    if (method == "getFontList") {
        auto list = json::array();
        for (const auto& family : FontFamilies()) list.push_back({{"fontId", family}, {"displayName", family}});
        return {B_OK, list.dump(), {}};
    }
    const auto parsed = json::parse(arguments, nullptr, false);
    if (!parsed.is_object()) return {B_BAD_VALUE, "null", "Invalid arguments."};
    auto& fonts = fState->settings["fonts"];
    auto finish = [&](const char* event, json details) {
        SaveSettings();
        {
            std::lock_guard lock(sFontsLock);
            sFonts = fonts;
        }
        FontsChanged();
        Notify(event, json::array({details}).dump());
        return Answer {};
    };
    if (method == "getFont" || method == "setFont" || method == "clearFont") {
        const std::string name = parsed.value("genericFamily", std::string()), script = parsed.value("script", std::string("Zyyy"));
        const auto* family = std::find_if(std::begin(kGenericFamilies), std::end(kGenericFamilies), [&](const auto& entry) { return name == entry.name; });
        if (family == std::end(kGenericFamilies)) return {B_BAD_VALUE, "null", "Invalid genericFamily."};
        const bool controllable = family->field && script == "Zyyy";
        const json* chosen = fonts.contains(name) && script == "Zyyy" ? &fonts[name] : nullptr;
        if (method == "getFont") {
            json answer = {{"fontId", chosen ? (*chosen)["value"] : json(script == "Zyyy" ? family->fallback : "")}, {"controllable", controllable},
                {"controller", chosen ? (*chosen)["controller"] : json("")}};
            return {B_OK, answer.dump(), {}};
        }
        if (!controllable)
            return {B_NOT_ALLOWED, "null", script == "Zyyy" ? "Summit has no setting for this generic family." : "Summit sets fonts for all scripts together (script Zyyy)."};
        if (chosen && (*chosen)["controller"] != extension) return {B_NOT_ALLOWED, "null", "Another extension controls this setting."};
        if (method == "clearFont") {
            if (!chosen) return {};
            fonts.erase(name);
            return finish("fontSettings.onFontChanged", {{"fontId", family->fallback}, {"genericFamily", name}, {"script", "Zyyy"}, {"controller", ""}, {"controllable", true}});
        }
        const std::string font = parsed.value("fontId", std::string());
        const auto families = FontFamilies();
        if (!font.empty() && std::find(families.begin(), families.end(), font) == families.end()) return {B_BAD_VALUE, "null", "No font has that fontId."};
        if (font.empty()) fonts.erase(name);
        else fonts[name] = {{"value", font}, {"controller", extension}};
        return finish("fontSettings.onFontChanged", {{"fontId", font.empty() ? family->fallback : font}, {"genericFamily", name}, {"script", "Zyyy"},
            {"controller", font.empty() ? "" : extension}, {"controllable", true}});
    }
    for (const auto& size : kFontSizes) {
        const std::string get = std::string("get") + size.name, set = std::string("set") + size.name, clear = std::string("clear") + size.name;
        if (method != get && method != set && method != clear) continue;
        const json* chosen = fonts.contains(size.name) ? &fonts[size.name] : nullptr;
        if (method == get) {
            int fallback = size.fallback;
            if (!std::strcmp(size.name, "MinimumFontSize")) fallback = fShared->Read([](const Profile& profile) { return profile.minimumFontSize; });
            json answer = {{"pixelSize", chosen ? (*chosen)["value"] : json(fallback)}, {"controllable", true},
                {"controller", chosen ? (*chosen)["controller"] : json("")}};
            return {B_OK, answer.dump(), {}};
        }
        if (chosen && (*chosen)["controller"] != extension) return {B_NOT_ALLOWED, "null", "Another extension controls this setting."};
        if (method == clear) {
            if (!chosen) return {};
            fonts.erase(size.name);
            return finish(size.event, {{"pixelSize", size.fallback}, {"controller", ""}, {"controllable", true}});
        }
        const auto pixels = parsed.find("pixelSize");
        if (pixels == parsed.end() || !pixels->is_number_integer() || *pixels < size.minimum || *pixels > size.maximum)
            return {B_BAD_VALUE, "null", "Invalid pixelSize."};
        fonts[size.name] = {{"value", *pixels}, {"controller", extension}};
        return finish(size.event, {{"pixelSize", *pixels}, {"controller", extension}, {"controllable", true}});
    }
    return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
}

std::string ExtensionNamespaces::FontSettingsKey()
{
    std::lock_guard lock(sFontsLock);
    return sFonts.empty() ? std::string() : sFonts.dump();
}

void ExtensionNamespaces::AddFontPageSettings(BMessage& settings, int userMinimumFontSize)
{
    std::lock_guard lock(sFontsLock);
    for (const auto& family : kGenericFamilies) {
        if (!family.field) continue;
        const auto chosen = sFonts.find(family.name);
        settings.AddString(family.field, chosen != sFonts.end() ? (*chosen)["value"].get<std::string>().c_str() : family.fallback);
    }
    for (const auto& size : kFontSizes) {
        const auto chosen = sFonts.find(size.name);
        const int fallback = !std::strcmp(size.name, "MinimumFontSize") ? userMinimumFontSize : size.fallback;
        settings.AddInt32(size.field, chosen != sFonts.end() ? (*chosen)["value"].get<int>() : fallback);
    }
}

void ExtensionNamespaces::FontsChanged()
{
    // Every window reads the aids (and these fonts) again and applies them.
    fShared->Change([](Profile&) -> uint32 { return SharedProfile::kSettingsChanged; });
}

// browserSettings (#395): Firefox's settings. Those Summit has a preference
// for can be set; the rest answer Summit's behaviour, not controllable.
ExtensionNamespaces::Answer ExtensionNamespaces::BrowserSettings(const std::string& method, const std::string& arguments, const std::string& extension)
{
    const auto parsed = json::parse(arguments, nullptr, false);
    if (!parsed.is_object()) return {B_BAD_VALUE, "null", "Invalid arguments."};
    const std::string name = parsed.value("setting", std::string());
    const auto [homeURL, zoomTextOnly, overrideColors] = fShared->Read([](const Profile& profile) {
        return std::tuple(profile.homeURL, profile.zoomTextOnly, profile.overrideColors);
    });
    // Fixed answers: what Summit does.
    static const std::map<std::string, json> fixed = {
        {"allowPopupsForUserEvents", true}, {"cacheEnabled", true}, {"closeTabsByDoubleClick", false},
        {"contextMenuShowEvent", "mouseup"}, {"ftpProtocolEnabled", false}, {"imageAnimationBehavior", "normal"},
        {"newTabPosition", "afterCurrent"}, {"openBookmarksInNewTabs", false}, {"openSearchResultsInNewTabs", false},
        {"openUrlbarResultsInNewTabs", false}, {"overrideContentColorScheme", "system"}, {"tabDetachingAllowed", true},
        {"tlsVersionRestrictionConfig", json::object({{"minimum", "TLSv1.2"}, {"maximum", "TLSv1.3"}})},
        {"useDocumentFonts", true}, {"verticalTabs", false}, {"webNotificationsDisabled", false}, {"zoomSiteSpecific", true},
        {"colorManagement.mode", "off"}, {"colorManagement.useNativeSRGB", false}, {"colorManagement.useWebRenderCompositor", false},
        {"newTabPageOverride", "about:newtab"},
    };
    auto& controlled = fState->settings["browserSettings"];
    json value;
    if (name == "homepageOverride") value = homeURL.empty() ? "about:home" : homeURL;
    else if (name == "zoomFullPage") value = !zoomTextOnly;
    else if (name == "overrideDocumentColors") value = overrideColors ? "always" : "never";
    else if (const auto found = fixed.find(name); found != fixed.end()) value = found->second;
    else return {B_BAD_VALUE, "null", "Unknown setting."};
    const bool controllable = name == "zoomFullPage" || name == "overrideDocumentColors";
    const json* chosen = controlled.contains(name) ? &controlled[name] : nullptr;
    if (method == "get") {
        json answer = {{"value", value}, {"controllable", controllable}, {"controller", chosen ? (*chosen)["controller"] : json("")}};
        return {B_OK, answer.dump(), {}};
    }
    if (method != "set" && method != "clear") return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
    if (!controllable || (chosen && (*chosen)["controller"] != extension)) return {B_OK, "false", {}};
    json wanted;
    if (method == "set") {
        const auto details = parsed.find("details");
        if (details == parsed.end() || !details->is_object() || !details->contains("value")) return {B_BAD_VALUE, "null", "details needs a value."};
        wanted = (*details)["value"];
        if (name == "zoomFullPage" && !wanted.is_boolean()) return {B_BAD_VALUE, "null", "zoomFullPage is a boolean."};
        if (name == "overrideDocumentColors" && wanted != "always" && wanted != "never" && wanted != "high-contrast-only")
            return {B_BAD_VALUE, "null", "overrideDocumentColors is \"always\", \"never\" or \"high-contrast-only\"."};
        // The user's own choice comes back when the extension clears it.
        controlled[name] = {{"controller", extension}, {"previous", chosen ? (*chosen)["previous"] : value}};
    } else {
        if (!chosen) return {B_OK, "false", {}};
        wanted = (*chosen)["previous"];
        controlled.erase(name);
    }
    SaveSettings();
    fShared->Change([&](Profile& profile) -> uint32 {
        if (name == "zoomFullPage") profile.zoomTextOnly = !wanted.get<bool>();
        else profile.overrideColors = wanted == "always";
        return SharedProfile::kSettingsChanged;
    });
    json now = name == "zoomFullPage" ? json(wanted.get<bool>()) : json(wanted == "always" ? "always" : "never");
    Notify("browserSettings.onChange", json::array({name, {{"value", now}, {"controllable", true},
        {"controller", method == "set" ? extension : std::string()}}}).dump());
    return {B_OK, "true", {}};
}

// contentSettings (#394): the per-site choices Summit has; the rest are
// not supported. Patterns name one site (PatternOrigins).
ExtensionNamespaces::Answer ExtensionNamespaces::ContentSettings(const std::string& method, const std::string& arguments, const std::string& extension)
{
    const auto parsed = json::parse(arguments, nullptr, false);
    if (!parsed.is_object()) return {B_BAD_VALUE, "null", "Invalid arguments."};
    const std::string name = parsed.value("setting", std::string());
    const auto details = parsed.value("details", json::object());
    const auto* setting = FindContentSetting(name);
    if (!setting) return {B_NOT_SUPPORTED, "null", "Summit has no per-site setting for " + name + "."};
    if (details.value("scope", std::string("regular")) == "incognito_session_only")
        return {B_NOT_SUPPORTED, "null", "Summit does not keep settings for private windows only."};
    auto& owned = fState->settings["contentSettings"][extension];
    if (!owned.is_array()) owned = json::array();
    if (method == "get") {
        const std::string origin = OriginOf(details.value("primaryUrl", std::string()));
        if (origin.empty()) return {B_BAD_VALUE, "null", "primaryUrl must be an http or https address."};
        std::string value = setting->fallback;
        fShared->Read([&](const Profile& profile) {
            if (!std::strcmp(setting->permission, "javascript")) {
                if (profile.ShieldChoices(CrossSiteCookieSite(origin)).shields.scriptsOff) value = "block";
                return 0;
            }
            const auto permission = profile.sitePermissions.find(setting->permission);
            if (permission == profile.sitePermissions.end()) return 0;
            const auto entry = permission->second.find(origin);
            if (entry != permission->second.end()) value = entry->second ? "allow" : "block";
            return 0;
        });
        return {B_OK, json({{"setting", value}}).dump(), {}};
    }
    if (method == "set") {
        std::string error;
        const auto origins = PatternOrigins(details.value("primaryPattern", std::string()), error);
        if (origins.empty()) return {B_BAD_VALUE, "null", error};
        if (details.contains("secondaryPattern") && details["secondaryPattern"] != "<all_urls>")
            return {B_NOT_SUPPORTED, "null", "Summit does not support secondaryPattern."};
        const std::string value = details.value("setting", std::string());
        int32 state;
        if (value == "allow") state = 1;
        else if (value == "block") state = 0;
        else if (value == "ask" && setting->ask) state = -1;
        else return {B_BAD_VALUE, "null", "Invalid setting value for " + name + "."};
        // JavaScript has no "allowed" choice: allowing is having none.
        if (!std::strcmp(setting->permission, "javascript") && state == 1) state = -1;
        for (const auto& origin : origins) {
            fSitePermission(setting->permission, origin, state);
            const json pair = json::array({setting->permission, origin});
            if (std::find(owned.begin(), owned.end(), pair) == owned.end()) owned.push_back(pair);
        }
        SaveSettings();
        return {};
    }
    if (method == "clear") {
        // What this extension set for this setting.
        json kept = json::array();
        for (const auto& pair : owned) {
            if (pair.is_array() && pair.size() == 2 && pair[0] == setting->permission) fSitePermission(setting->permission, pair[1].get<std::string>(), -1);
            else kept.push_back(pair);
        }
        owned = kept;
        SaveSettings();
        return {};
    }
    return {B_NOT_SUPPORTED, "null", "Summit does not support this method."};
}

} // namespace summit
#endif
