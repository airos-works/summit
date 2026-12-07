#pragma once
// The namespaces of #393-#395 the browser answers for extensions
// (B_WEBKIT_BROWSER_NAMESPACE, WebKitContext.h): readingList, power,
// system.*, fontSettings, browserSettings and contentSettings.
#include <Message.h>
#include <SupportDefs.h>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class BWebKitContext;

namespace summit {
class SharedProfile;

class ExtensionNamespaces {
public:
    // A change to a site's permission or JavaScript, as Preferences makes it
    // (kSitePermissionChange: 1 allows, 0 blocks, -1 forgets).
    using SitePermissionChange = std::function<void(const std::string& permission, const std::string& origin, int32 state)>;
    ExtensionNamespaces(std::shared_ptr<SharedProfile>, std::shared_ptr<BWebKitContext>, SitePermissionChange);
    ~ExtensionNamespaces();

    // Answers the command (RespondToBrowserCommandWithData).
    void Command(const BMessage&, uint64 identifier);
    // The Reading List changed (kReadingListChanged): extensions' events.
    void ReadingListChanged();
    void ExtensionUninstalled(const std::string& identifier);

    // The page settings (BWebKitView::SetPageSettings fields) for the fonts
    // and sizes extensions chose (fontSettings); empty when none did. With
    // the user's minimum font size for when no extension chose one.
    static std::string FontSettingsKey();
    static void AddFontPageSettings(BMessage&, int userMinimumFontSize);

private:
    struct Answer {
        status_t status = B_OK;
        std::string data = "null";
        std::string error;
    };
    Answer ReadingList(const std::string& method, const std::string& arguments);
    Answer Power(const std::string& method, const std::string& arguments, const std::string& extension);
    Answer System(const std::string& method, const std::string& arguments);
    Answer FontSettings(const std::string& method, const std::string& arguments, const std::string& extension);
    Answer BrowserSettings(const std::string& method, const std::string& arguments, const std::string& extension);
    Answer ContentSettings(const std::string& method, const std::string& arguments, const std::string& extension);
    void Notify(const std::string& event, const std::string& json);
    void SaveSettings();
    // The windows apply the fonts again (kSettingsChanged).
    void FontsChanged();

    std::shared_ptr<SharedProfile> fShared;
    std::weak_ptr<BWebKitContext> fContext;
    SitePermissionChange fSitePermission;
    struct State;
    std::unique_ptr<State> fState;
};

} // namespace summit
