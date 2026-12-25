#include "UploadFolders.h"

#include "Browser.h"
#include "core/LoadError.h"
#include "core/UploadFolder.h"

#include <dlfcn.h>

#include <memory>
#include <thread>

namespace summit::desktop {

namespace {

// The engine holds files outside the home folder open for the page, and a
// process may have 65536 of them at most.
constexpr size_t kMostFiles = 50000;

template<typename Function> Function Engine(const char* name)
{
    return reinterpret_cast<Function>(dlsym(RTLD_DEFAULT, name));
}

using Wants = gboolean (*)(WebKitFileChooserRequest*);
using Select = void (*)(WebKitFileChooserRequest*, const char* folder, const char* const* files);
using Address = char* (*)(WebKitFileChooserRequest*);

const auto kWants = Engine<Wants>("webkit_summit_file_chooser_request_wants_folder");
const auto kSelect = Engine<Select>("webkit_summit_file_chooser_request_select_folder");
const auto kAddress = Engine<Address>("webkit_summit_file_chooser_request_dup_address");

using Request = std::shared_ptr<WebKitFileChooserRequest>;

struct Chosen {
    uint64_t tab;
    Request request;
    std::string folder, name;
    summit::UploadFolder files;
};

// Answered on the way: the last reference to a request cancels it.
void Give(const Chosen& chosen)
{
    std::vector<const char*> files;
    files.reserve(chosen.files.files.size() + 1);
    for (const auto& file : chosen.files.files)
        files.push_back(file.c_str());
    files.push_back(nullptr);
    kSelect(chosen.request.get(), chosen.folder.c_str(), files.data());
}

void Read(const std::shared_ptr<Chosen>& chosen)
{
    auto* tab = Browser::shared().findTab(chosen->tab);
    auto* delegate = tab ? tab->window().delegate() : nullptr;
    if (!delegate)
        return webkit_file_chooser_request_cancel(chosen->request.get());
    // An empty folder gives nothing away.
    if (chosen->files.files.empty())
        return Give(*chosen);
    if (chosen->files.more) {
        delegate->askQuestion(summit::UploadFolderTooBig(chosen->name, kMostFiles), [chosen](bool another) {
            auto* tab = another ? Browser::shared().findTab(chosen->tab) : nullptr;
            if (auto* delegate = tab ? tab->window().delegate() : nullptr)
                delegate->showFileChooser(*tab, chosen->request.get());
            else
                webkit_file_chooser_request_cancel(chosen->request.get());
        });
        return;
    }
    g_autofree char* address = kAddress(chosen->request.get());
    delegate->askQuestion(summit::AskToUploadFolder(chosen->name, chosen->files.files.size(), summit::LoadFailureHost(address ? address : "")), [chosen](bool upload) {
        if (upload)
            Give(*chosen);
        else
            webkit_file_chooser_request_cancel(chosen->request.get());
    });
}

} // namespace

bool WantsFolder(WebKitFileChooserRequest* request)
{
    return kWants && kSelect && kAddress && kWants(request);
}

void GiveFolder(uint64_t tab, WebKitFileChooserRequest* request, const std::string& folder)
{
    g_autofree char* name = g_filename_display_basename(folder.c_str());
    auto chosen = std::make_shared<Chosen>(Chosen { tab, Request(WEBKIT_FILE_CHOOSER_REQUEST(g_object_ref(request)), g_object_unref), folder, name, { } });
    std::thread([chosen = std::move(chosen)]() mutable {
        chosen->files = summit::ReadUploadFolder(chosen->folder, kMostFiles);
        // The request goes on the main thread too.
        g_idle_add_once([](gpointer data) {
            std::unique_ptr<std::shared_ptr<Chosen>> chosen(static_cast<std::shared_ptr<Chosen>*>(data));
            Read(*chosen);
        }, new std::shared_ptr<Chosen>(std::move(chosen)));
    }).detach();
}

} // namespace summit::desktop
