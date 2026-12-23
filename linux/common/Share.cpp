// Summit for Linux: Share (summit#145), as air/OS's BrowserWindow::SharePage,
// ShowShareMenu and ShareChosen: File › Share… for the page (its address
// without tracking parameters, #324) and navigator.share() (Web Share, files
// too), answered from a menu at the pointer: Copy Link, Copy Text, E-mail…
// (the desktop's mail application, mailto:) and Save Files to Downloads.
#include "Browser.h"
#include "Protections.h"

#include <filesystem>
#include <fstream>

extern "C" {
typedef void (*WebKitSummitShareFunc)(WebKitWebView*, const char* title, const char* text, const char* url,
    const char* const* fileNames, GBytes* const* fileData, guint fileCount, guint64 request, gpointer userData);
void webkit_summit_web_view_set_share_handler(WebKitWebView*, WebKitSummitShareFunc, gpointer userData);
void webkit_summit_answer_share(guint64 request, gboolean shared);
}

namespace summit::desktop {

namespace {

// RFC 6068: everything but unreserved characters escaped, lines as CRLF.
std::string MailtoEncode(const std::string& text)
{
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string encoded;
    for (size_t index = 0; index < text.size(); ++index) {
        const unsigned char character = text[index];
        if (character == '\n' && (!index || text[index - 1] != '\r')) {
            encoded += "%0D%0A";
            continue;
        }
        if (std::isalnum(character) || std::strchr("-._~", character))
            encoded += static_cast<char>(character);
        else {
            encoded += '%';
            encoded += hex[character >> 4];
            encoded += hex[character & 15];
        }
    }
    return encoded;
}

// A shared file's name as a name in the Downloads folder: no folders, no
// control characters, no hidden files.
std::string SharedFileName(std::string name)
{
    for (auto& character : name) {
        if (character == '/' || static_cast<unsigned char>(character) < 0x20)
            character = '-';
    }
    while (!name.empty() && name.front() == '.')
        name.erase(0, 1);
    if (name.empty())
        name = "shared file";
    if (name.size() > 200)
        name.resize(200);
    return name;
}

} // namespace

void Browser::watchShares(Tab& tab)
{
    if (!tab.view())
        return;
    webkit_summit_web_view_set_share_handler(tab.view(),
        [](WebKitWebView* view, const char* title, const char* text, const char* url, const char* const* names, GBytes* const* data,
            guint count, guint64 request, gpointer) {
            auto& browser = Browser::shared();
            auto share = std::make_shared<ShareRequest>();
            share->request = request;
            share->title = title ? title : "";
            share->text = text ? text : "";
            share->url = url ? url : "";
            for (guint i = 0; i < count; ++i) {
                gsize size = 0;
                const auto* bytes = static_cast<const uint8_t*>(g_bytes_get_data(data[i], &size));
                share->files.emplace_back(names[i] ? names[i] : "", std::vector<uint8_t>(bytes, bytes + size));
            }
            // Only the selected tab of a window shows a menu (as air/OS).
            for (auto& window : browser.windows()) {
                for (auto& tab : window->tabs()) {
                    if (tab->view() != view)
                        continue;
                    share->tab = tab->id();
                    auto* delegate = window->delegate();
                    if (window->selected() == tab.get() && delegate && delegate->showShareMenu(share))
                        return;
                    browser.answerShare(*share, false);
                    return;
                }
            }
            browser.answerShare(*share, false);
        },
        nullptr);
}

void Browser::sharePage(Tab& tab)
{
    const std::string url = tab.url();
    if (url.rfind("https://", 0) && url.rfind("http://", 0))
        return;
    auto* delegate = tab.window().delegate();
    if (!delegate)
        return;
    auto share = std::make_shared<ShareRequest>();
    share->tab = tab.id();
    share->title = tab.title();
    share->url = protections().cleanForSharing(url);
    delegate->showShareMenu(share);
}

void Browser::emailPage(Tab& tab)
{
    const std::string url = tab.url();
    if (url.rfind("https://", 0) && url.rfind("http://", 0))
        return;
    openExternal(tab, "mailto:?subject=" + MailtoEncode(tab.title()) + "&body=" + MailtoEncode(protections().cleanForSharing(url)), true, true);
}

void Browser::answerShare(ShareRequest& share, bool shared)
{
    if (share.answered)
        return;
    share.answered = true;
    if (share.request)
        webkit_summit_answer_share(share.request, shared);
}

void Browser::shareChosen(const std::shared_ptr<ShareRequest>& share, const std::string& action)
{
    Tab* tab = nullptr;
    for (auto& window : fWindows) {
        for (auto& each : window->tabs())
            if (each->id() == share->tab)
                tab = each.get();
    }
    bool shared = false;
    if (action == "email" && tab) {
        // A new message with the title as its subject: the desktop's mail
        // application.
        std::string body = share->text;
        if (!share->url.empty())
            body += (body.empty() ? "" : "\n\n") + share->url;
        openExternal(*tab, "mailto:?subject=" + MailtoEncode(share->title) + "&body=" + MailtoEncode(body), true, true);
        shared = true;
    } else if (action == "files" && !share->files.empty()) {
        // Never over a file that is there: "name 2.ext".
        const std::filesystem::path folder = downloadDirectory();
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        int saved = 0;
        for (const auto& [fileName, bytes] : share->files) {
            const std::filesystem::path name = SharedFileName(fileName);
            std::filesystem::path path = folder / name;
            for (int copy = 2; std::filesystem::exists(path, error) && copy < 1000; ++copy)
                path = folder / (name.stem().string() + " " + std::to_string(copy) + name.extension().string());
            std::ofstream output(path, std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!output) {
                if (tab && tab->window().delegate())
                    tab->window().delegate()->notice("Could not write " + path.string());
                break;
            }
            ++saved;
        }
        shared = saved > 0;
        if (shared && tab && tab->window().delegate())
            tab->window().delegate()->notice(saved == 1 ? "Saved the shared file to Downloads" : "Saved " + std::to_string(saved) + " shared files to Downloads");
    }
    answerShare(*share, shared);
}

} // namespace summit::desktop
