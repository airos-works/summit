#include "Share.h"
#include "MainThread.h"
#include "Script.h"
#include "core/Address.h"
#include "core/PageSelection.h"
#include "core/TabOrganizer.h"

#include <WebKit/WKArray.h>
#include <WebKit/WKData.h>
#include <WebKit/WKDictionary.h>
#include <WebKit/WKString.h>
#include <roapi.h>
#include <shobjidl_core.h>
#include <windows.applicationmodel.datatransfer.h>
#include <windows.foundation.h>
#include <windows.storage.h>
#include <windows.storage.streams.h>
#include <wrl/client.h>
#include <wrl/event.h>
#include <wrl/implements.h>
#include <wrl/wrappers/corewrappers.h>

namespace summit::win {
namespace {
namespace wf = ABI::Windows::Foundation;
namespace transfer = ABI::Windows::ApplicationModel::DataTransfer;
namespace storage = ABI::Windows::Storage;
using namespace Microsoft::WRL;
using Wrappers::HStringReference;
using Files = wf::Collections::IIterable<storage::IStorageItem*>;
using FilesIterator = wf::Collections::IIterator<storage::IStorageItem*>;

// Handlers that Windows may call on any thread.
template<typename Handler, typename Call> ComPtr<Handler> agile(Call call)
{
    return Callback<Implements<RuntimeClassFlags<ClassicCom>, Handler, FtmBase>>(std::move(call));
}

class FileIterator : public RuntimeClass<RuntimeClassFlags<WinRtClassicComMix>, FilesIterator, FtmBase> {
    InspectableClass(L"Summit.FileIterator", BaseTrust)
public:
    explicit FileIterator(std::vector<ComPtr<storage::IStorageItem>> files) : files(std::move(files)) { }
    IFACEMETHODIMP get_Current(storage::IStorageItem** out) override
    {
        return at < files.size() ? files[at].CopyTo(out) : E_BOUNDS;
    }
    IFACEMETHODIMP get_HasCurrent(boolean* out) override
    {
        *out = at < files.size();
        return S_OK;
    }
    IFACEMETHODIMP MoveNext(boolean* out) override
    {
        if (at < files.size()) ++at;
        return get_HasCurrent(out);
    }
private:
    std::vector<ComPtr<storage::IStorageItem>> files;
    size_t at = 0;
};

class FileList : public RuntimeClass<RuntimeClassFlags<WinRtClassicComMix>, Files, FtmBase> {
    InspectableClass(L"Summit.FileList", BaseTrust)
public:
    explicit FileList(std::vector<ComPtr<storage::IStorageItem>> files) : files(std::move(files)) { }
    IFACEMETHODIMP First(FilesIterator** out) override { return Make<FileIterator>(files).CopyTo(out); }
private:
    std::vector<ComPtr<storage::IStorageItem>> files;
};

template<typename T> ComPtr<T> factory(const wchar_t* name)
{
    ComPtr<T> result;
    RoGetActivationFactory(HStringReference(name, unsigned(wcslen(name))).Get(), IID_PPV_ARGS(&result));
    return result;
}

// The program that gets a file asks for its bytes.
HRESULT writeFile(storage::Streams::IDataWriterFactory* writers, const std::vector<uint8_t>& data, storage::Streams::IOutputStream* output)
{
    ComPtr<storage::Streams::IOutputStream> target(output);
    ComPtr<storage::IStreamedFileDataRequest> stream;
    ComPtr<storage::Streams::IDataWriter> writer;
    ComPtr<wf::IAsyncOperation<UINT32>> store;
    HRESULT result = target.As(&stream);
    if (FAILED(result)) return result;
    result = writers->CreateDataWriter(output, &writer);
    if (SUCCEEDED(result)) result = writer->WriteBytes(UINT32(data.size()), const_cast<BYTE*>(data.data()));
    if (SUCCEEDED(result)) result = writer->StoreAsync(&store);
    if (SUCCEEDED(result))
        result = store->put_Completed(agile<wf::IAsyncOperationCompletedHandler<UINT32>>([stream, writer](auto*, AsyncStatus status) {
            ComPtr<wf::IClosable> end;
            if (status == AsyncStatus::Completed) stream.As(&end);
            if (end) end->Close();
            else stream->FailAndClose(storage::StreamedFileFailureMode_Failed);
            return S_OK;
        }).Get());
    if (FAILED(result)) stream->FailAndClose(storage::StreamedFileFailureMode_Failed);
    return S_OK;
}

std::wstring fileName(std::wstring name)
{
    for (auto& character : name)
        if (character < 0x20 || wcschr(L"<>:\"/\\|?*", character)) character = L'-';
    while (!name.empty() && (name.back() == L'.' || name.back() == L' ')) name.pop_back();
    while (!name.empty() && (name.front() == L'.' || name.front() == L' ')) name.erase(0, 1);
    // The end says what it is.
    if (name.size() > 120) name.erase(80, name.size() - 120);
    return name.empty() ? L"Shared file" : name;
}
}

// Windows' dialog can take seconds to come, not come at all, and go without a
// word. While it is there, it is in front.
static void checkLater(HWND, UINT milliseconds);

struct Sharing : std::enable_shared_from_this<Sharing> {
    HWND window = nullptr;
    ShareItem item;
    std::function<void(bool)> done;
    ComPtr<IDataTransferManagerInterop> interop;
    ComPtr<transfer::IDataTransferManager> manager;
    EventRegistrationToken token {};
    std::vector<ComPtr<storage::IStorageItem>> files;
    size_t waiting = 0;
    bool chosen = false;

    void end(bool shared)
    {
        if (manager) manager->remove_DataRequested(token);
        manager.Reset();
        item = {};
        files.clear();
        if (auto call = std::exchange(done, {})) call(shared || chosen);
        if (window) checkLater(window, 1000);
    }

    // Windows answers on a thread of its choice.
    static auto answer(std::weak_ptr<Sharing> self, bool shared)
    {
        return [self, shared](auto*, auto*) {
            onMain([self, shared] {
                if (auto sharing = self.lock()) sharing->end(shared);
            });
            return S_OK;
        };
    }

    HRESULT fill(transfer::IDataRequestedEventArgs* args)
    {
        ComPtr<transfer::IDataRequest> request;
        ComPtr<transfer::IDataPackage> package;
        ComPtr<transfer::IDataPackagePropertySet> about;
        ComPtr<transfer::IDataPackage2> links;
        if (FAILED(args->get_Request(&request)) || FAILED(request->get_Data(&package)) || FAILED(package->get_Properties(&about))) return S_OK;
        // The dialog does not open without a title.
        const auto site = item.url.empty() ? std::string() : SiteName(item.url);
        const auto title = wide(!item.title.empty() ? item.title : !site.empty() ? site : "Summit");
        about->put_Title(HStringReference(title.c_str(), unsigned(title.size())).Get());
        if (!site.empty()) about->put_Description(HStringReference(wide(site).c_str()).Get());
        about->put_ApplicationName(HStringReference(L"Summit").Get());
        auto text = wide(item.text);
        if (!item.url.empty()) {
            const auto address = wide(item.url);
            ComPtr<wf::IUriRuntimeClass> uri;
            if (auto uris = factory<wf::IUriRuntimeClassFactory>(RuntimeClass_Windows_Foundation_Uri)) uris->CreateUri(HStringReference(address.c_str(), unsigned(address.size())).Get(), &uri);
            // Only web addresses are links to Windows.
            if (!uri || FAILED(package.As(&links)) || FAILED(links->SetWebLink(uri.Get()))) text += (text.empty() ? L"" : L"\n") + address;
        }
        if (!text.empty()) package->SetText(HStringReference(text.c_str(), unsigned(text.size())).Get());
        if (!files.empty()) package->SetStorageItemsReadOnly(Make<FileList>(files).Get());
        const auto self = weak_from_this();
        EventRegistrationToken ignored;
        ComPtr<transfer::IDataPackage3> finished;
        ComPtr<transfer::IDataPackage4> canceled;
        if (SUCCEEDED(package.As(&finished)))
            finished->add_ShareCompleted(agile<wf::ITypedEventHandler<transfer::DataPackage*, transfer::ShareCompletedEventArgs*>>(answer(self, true)).Get(), &ignored);
        if (SUCCEEDED(package.As(&canceled)))
            canceled->add_ShareCanceled(agile<wf::ITypedEventHandler<transfer::DataPackage*, IInspectable*>>(answer(self, false)).Get(), &ignored);
        return S_OK;
    }

    void show()
    {
        const auto self = weak_from_this();
        const auto requested = Callback<wf::ITypedEventHandler<transfer::DataTransferManager*, transfer::DataRequestedEventArgs*>>(
            [self](transfer::IDataTransferManager*, transfer::IDataRequestedEventArgs* args) {
                auto sharing = self.lock();
                return sharing ? sharing->fill(args) : S_OK;
            });
        // Not every program says when it has it.
        const auto picked = Callback<wf::ITypedEventHandler<transfer::DataTransferManager*, transfer::TargetApplicationChosenEventArgs*>>(
            [self](auto*, auto*) {
                if (auto sharing = self.lock()) sharing->chosen = true;
                return S_OK;
            });
        EventRegistrationToken ignored;
        if (FAILED(interop->GetForWindow(window, IID_PPV_ARGS(&manager))) || FAILED(manager->add_DataRequested(requested.Get(), &token))
            || FAILED(manager->add_TargetApplicationChosen(picked.Get(), &ignored))
            || FAILED(interop->ShowShareUIForWindow(window))) end(false);
        else checkLater(window, 30000);
    }

    void start()
    {
        const auto items = factory<storage::IStorageFileStatics>(RuntimeClass_Windows_Storage_StorageFile);
        const auto writers = factory<storage::Streams::IDataWriterFactory>(RuntimeClass_Windows_Storage_Streams_DataWriter);
        files.resize(item.files.size());
        waiting = files.size();
        if (!waiting) return show();
        for (size_t index = 0; index < item.files.size(); ++index) {
            const auto name = fileName(item.files[index].name);
            ComPtr<wf::IAsyncOperation<storage::StorageFile*>> made;
            auto bytes = agile<storage::IStreamedFileDataRequestedHandler>([data = item.files[index].data, writers](storage::Streams::IOutputStream* output) {
                return writeFile(writers.Get(), *data, output);
            });
            auto ready = agile<wf::IAsyncOperationCompletedHandler<storage::StorageFile*>>([self = weak_from_this(), index](wf::IAsyncOperation<storage::StorageFile*>* made, AsyncStatus) {
                ComPtr<storage::IStorageFile> file;
                ComPtr<storage::IStorageItem> entry;
                if (SUCCEEDED(made->GetResults(&file))) file.As(&entry);
                onMain([self, index, entry] {
                    auto sharing = self.lock();
                    if (!sharing || !sharing->done) return;
                    if (!entry) return sharing->end(false);
                    sharing->files[index] = entry;
                    if (!--sharing->waiting) sharing->show();
                });
                return S_OK;
            });
            if (!items || !writers || FAILED(items->CreateStreamedFileAsync(HStringReference(name.c_str(), unsigned(name.size())).Get(), bytes.Get(), nullptr, &made))
                || FAILED(made->put_Completed(ready.Get()))) return end(false);
        }
    }
};

// The window takes clicks again, should Windows have forgotten to enable it.
static void enableAgain(HWND hwnd)
{
    if (IsWindowEnabled(hwnd)) return;
    const auto popup = GetWindow(hwnd, GW_ENABLEDPOPUP);
    DWORD process = 0;
    if (popup && popup != hwnd && IsWindowVisible(popup)) GetWindowThreadProcessId(popup, &process);
    if (process == GetCurrentProcessId()) return; // a question of Summit's own
    wchar_t front[64] {};
    GetClassNameW(GetForegroundWindow(), front, int(std::size(front)));
    if (wcscmp(front, L"ApplicationFrameWindow")) EnableWindow(hwnd, TRUE);
    else checkLater(hwnd, 1000); // the dialog, on its way out
}

static void checkLater(HWND hwnd, UINT milliseconds)
{
    SetTimer(hwnd, 0x53686172, milliseconds, [](HWND hwnd, UINT, UINT_PTR timer, DWORD) {
        KillTimer(hwnd, timer);
        if (!Application::shared) return;
        for (const auto& window : Application::shared->windows) {
            if (window->hwnd != hwnd || !window->sharing) continue;
            if (!window->sharing->done) enableAgain(hwnd);
            else if (!window->sharing->waiting && GetForegroundWindow() == hwnd) window->sharing->end(false);
            return;
        }
    });
}

bool share(Window& window, ShareItem item, std::function<void(bool)> done)
{
    auto next = std::make_shared<Sharing>();
    next->window = window.hwnd;
    next->item = std::move(item);
    next->done = done ? std::move(done) : [](bool) { };
    next->interop = factory<IDataTransferManagerInterop>(RuntimeClass_Windows_ApplicationModel_DataTransfer_DataTransferManager);
    if (!next->interop) {
        next->end(false);
        return false;
    }
    // One whose dialog never said how it ended.
    if (auto before = std::exchange(window.sharing, next)) before->end(false);
    next->start();
    return true;
}

namespace {
// engine/windows/share.patch.
template<typename Call> Call engineCall(const char* name)
{
    HMODULE engine = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&WKStringGetTypeID), &engine);
    return engine ? reinterpret_cast<Call>(GetProcAddress(engine, name)) : nullptr;
}
const auto setCallback = engineCall<void (*)(WKViewRef, bool (*)(WKDictionaryRef, const void*), const void*)>("WKViewSetShareCallback");
const auto answerShare = engineCall<void (*)(WKViewRef, bool)>("WKViewAnswerShare");

template<typename T> T item(WKDictionaryRef values, const wchar_t* name, WKTypeID type)
{
    const auto value = WKDictionaryGetItemForKey(values, wkString(name).get());
    return value && WKGetTypeID(value) == type ? static_cast<T>(value) : nullptr;
}

std::string words(WKDictionaryRef values, const wchar_t* name)
{
    const auto value = item<WKStringRef>(values, name, WKStringGetTypeID());
    return value ? utf8(string(value)) : std::string();
}

bool asked(WKDictionaryRef values, const void* info)
{
    auto& tab = *static_cast<Tab*>(const_cast<void*>(info));
    auto& window = tab.window;
    // Only the page the person looks at.
    if (window.closing || window.tab() != &tab || GetForegroundWindow() != window.hwnd) return false;
    ShareItem shared { words(values, L"title"), words(values, L"text"), words(values, L"url"), {} };
    if (const auto files = item<WKArrayRef>(values, L"files", WKArrayGetTypeID()))
        for (size_t index = 0; index < WKArrayGetSize(files); ++index) {
            const auto entry = static_cast<WKDictionaryRef>(WKArrayGetItemAtIndex(files, index));
            const auto data = item<WKDataRef>(entry, L"data", WKDataGetTypeID());
            const auto* bytes = data ? WKDataGetBytes(data) : nullptr;
            shared.files.push_back({ wide(words(entry, L"name")), std::make_shared<std::vector<uint8_t>>(bytes, bytes + (data ? WKDataGetSize(data) : 0)) });
        }
    // Not a window of Windows' from inside the engine's question.
    onMain([id = tab.id, shared = std::move(shared)]() mutable {
        auto* tab = tabWithID(id);
        if (!tab || !tab->view) return;
        const auto view = tab->view.get();
        share(tab->window, std::move(shared), [id, view](bool done) {
            // Its page may be gone, or the tab have another view.
            if (auto* tab = tabWithID(id); tab && tab->view.get() == view) answerShare(view, done);
        });
    });
    return true;
}
}

void shareReturned(Window& window)
{
    if (window.sharing && !window.sharing->waiting) checkLater(window.hwnd, window.sharing->done ? 10000 : 1000);
}

bool canTakeShares() { return setCallback && answerShare; }

void takeShares(Tab& tab)
{
    if (canTakeShares() && !tab.window.tor) setCallback(tab.view.get(), asked, &tab);
}

void leaveShares(Tab& tab)
{
    if (setCallback) setCallback(tab.view.get(), nullptr, nullptr);
}

void Window::sharePage()
{
    const auto& record = tab()->record;
    if (!record.url.starts_with("http:") && !record.url.starts_with("https:")) return;
    shareLink(record.url, record.title);
}

// Without what follows the person around, as Copy clean link, and without a
// name and password.
void Window::shareLink(const std::string& url, const std::string& title)
{
    if (!share(*this, { title, "", linkRules().CleanForSharing(url), {} })) showToast(L"Windows can’t share from here.");
}

void Window::shareSelection()
{
    if (!tab() || !tab()->page) return;
    askWorld(*tab(), L"summit-selection", pageselection::kSelectionForFindScript, [](Tab& tab, std::optional<std::string> selected) {
        auto text = Trim(selected.value_or(""));
        if (text.empty()) {
            MessageBeep(MB_OK);
            return;
        }
        onMain([id = tab.id, text = std::move(text)]() mutable {
            auto* tab = tabWithID(id);
            if (tab && !tab->window.closing && !share(tab->window, { tab->record.title, std::move(text), "", {} })) tab->window.showToast(L"Windows can’t share from here.");
        });
    });
}
}
