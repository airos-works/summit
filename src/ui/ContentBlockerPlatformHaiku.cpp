#include "ContentBlockerPlatformHaiku.h"
#include "SafeBrowsingService.h"
#include <WebKit/WebKitView.h>
#include <AppFileInfo.h>
#include <Application.h>
#include <File.h>
#include <FindDirectory.h>
#include <Looper.h>
#include <Message.h>
#include <Messenger.h>
#include <Path.h>
#include <PathFinder.h>
#include <Resources.h>
#include <Roster.h>
#include <mutex>

namespace summit {
namespace {

// The application's executable, for the texts built into it.
std::string ApplicationPath()
{
    app_info info;
    if (!be_app || be_app->GetAppInfo(&info) != B_OK) return { };
    BPath path(&info.ref);
    return path.InitCheck() == B_OK ? path.Path() : "";
}

// The engine's answers (B_WEBKIT_CONTENT_RULE_LIST_READY) arrive here.
class Replies : public BLooper {
public:
    Replies()
        : BLooper("content blocker")
    {
    }
    void MessageReceived(BMessage* message) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        if (message->what == B_WEBKIT_CONTENT_RULE_LIST_READY) {
            std::string error;
            if (const char* text = nullptr; message->FindString("error", &text) == B_OK) error = text && *text ? text : "failed";
            ContentBlockerService::Shared().EngineAnswered(message->GetUInt64("request", 0), error, message->GetInt64("size", 0),
                message->GetDouble("seconds", 0));
            return;
        }
#endif
        BLooper::MessageReceived(message);
    }
};

class PlatformHaiku final : public ContentBlockerPlatform {
public:
    ~PlatformHaiku() override
    {
        if (fReplies && fReplies->Lock()) fReplies->Quit();
    }
    bool Supported() const override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        return true;
#else
        return false;
#endif
    }
    void Compile(const std::string& store, const std::string& identifier, const std::string& sourcePath, uint64_t request) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        BWebKitCompileContentRuleList(store.c_str(), identifier.c_str(), sourcePath.c_str(), Messenger(), request);
#endif
    }
    void LookUp(const std::string& store, const std::string& identifier, uint64_t request) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        BWebKitLookUpContentRuleList(store.c_str(), identifier.c_str(), Messenger(), request);
#endif
    }
    void Remove(const std::string& store, const std::string& identifier) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        BWebKitRemoveContentRuleList(store.c_str(), identifier.c_str());
#endif
    }
    void SetActive(const std::vector<std::string>& identifiers) override
    {
#ifdef B_WEBKIT_HAS_CONTENT_BLOCKER
        BWebKitSetContentRuleLists(identifiers);
#endif
    }
    bool UncloaksTrackers() const override
    {
#ifdef B_WEBKIT_HAS_SHIELDS
        return true;
#else
        return false;
#endif
    }
    void SetCloakedTrackerHosts(const std::vector<std::string>& hosts) override
    {
#ifdef B_WEBKIT_HAS_SHIELDS
        BWebKitSetCloakedTrackerHosts(hosts);
#endif
    }
    // The package's (#747).
    std::filesystem::path PreparedLists() const override
    {
        BPath path;
        const std::string application = ApplicationPath();
        if (application.empty() || BPathFinder(application.c_str()).FindPath(B_FIND_PATH_DATA_DIRECTORY, "Summit/content-blocker", B_FIND_PATH_EXISTING_ONLY, path) != B_OK) return { };
        return path.Path();
    }
    std::string BuiltInText(const std::string& name) override
    {
        std::string path;
        {
            std::lock_guard lock(fPathMutex);
            if (fApplicationPath.empty()) fApplicationPath = ApplicationPath();
            path = fApplicationPath;
        }
        std::string text;
        BFile file(path.c_str(), B_READ_ONLY);
        BResources resources;
        if (file.InitCheck() == B_OK && resources.SetTo(&file) == B_OK) {
            size_t size = 0;
            const std::string resource = "blocker-" + name;
            if (const void* data = resources.LoadResource('RAWT', resource.c_str(), &size); data && size)
                text.assign(static_cast<const char*>(data), size);
        }
        return text;
    }
    // From the Locale preferences' settings (BLocaleRoster is in liblocale,
    // which Summit does not link).
    std::vector<std::string> Languages() override
    {
        std::vector<std::string> result;
        BPath path;
        BFile file;
        BMessage settings;
        if (find_directory(B_USER_SETTINGS_DIRECTORY, &path) == B_OK && path.Append("Locale settings") == B_OK
            && file.SetTo(path.Path(), B_READ_ONLY) == B_OK && settings.Unflatten(&file) == B_OK) {
            const char* language = nullptr;
            for (int32 i = 0; settings.FindString("language", i, &language) == B_OK && language; ++i)
                result.push_back(language);
        }
        return result;
    }
    Download Fetch(const std::string& url, const std::string& etag, const std::string& lastModified, bool plainHTTP,
        const std::atomic<bool>& stopping, std::string& error) override
    {
        auto download = DownloadBlockList(url, etag, lastModified, plainHTTP, stopping, error);
        return { download.status, std::move(download.body), std::move(download.etag), std::move(download.lastModified) };
    }

private:
    BMessenger Messenger()
    {
        std::lock_guard lock(fPathMutex);
        if (!fReplies) {
            fReplies = new Replies;
            fReplies->Run();
        }
        return BMessenger(fReplies);
    }

    std::mutex fPathMutex;
    std::string fApplicationPath;
    BLooper* fReplies = nullptr;
};

} // namespace

std::unique_ptr<ContentBlockerPlatform> MakeContentBlockerPlatformHaiku()
{
    return std::make_unique<PlatformHaiku>();
}
} // namespace summit
