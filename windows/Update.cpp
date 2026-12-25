// A separate process keeps downloads, signature verification and decompression
// off the UI thread and lets a check finish if the last window closes.
#include "core/ReleaseSignature.h"
#include "Instance.h"
#include "SystemProxy.h"
#include "core/OwnRequest.h"
#include "core/RequestRoute.h"
#include "core/UpdateCheck.h"
#include <windows.h>
#include <commctrl.h>
#include <winhttp.h>
#include <shlobj.h>
#include <openssl/evp.h>
#include <array>
#include <atomic>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
namespace fs = std::filesystem;
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr auto registry = L"Software\\airOS\\Summit";
constexpr auto release = L"/airos-works/summit/releases/download/latest-windows/";
constexpr auto tooLarge = "The update exceeds the download limit.";
constexpr auto unavailable = "The Windows release is unavailable. Try again later.";

// Only manual checks create a dialog. Its thread never waits for the
// network or Setup, and closing it leaves the update running silently.
struct Progress {
    enum Phase { Checking, Downloading, Verifying, Installing, Finished };
    std::atomic<Phase> phase { Checking };
    std::atomic<int> percent { -1 };
    // Published once by the worker before storing Finished.
    std::wstring heading, detail;
    bool success { false };

    bool show()
    {
        TASKDIALOG_BUTTON background { IDOK, L"Continue in background" };
        TASKDIALOGCONFIG config { sizeof(config) };
        config.dwFlags = TDF_CALLBACK_TIMER | TDF_SHOW_MARQUEE_PROGRESS_BAR | TDF_ALLOW_DIALOG_CANCELLATION;
        config.pszWindowTitle = title;
        config.pszMainInstruction = L"Checking for updates…";
        config.pszContent = L"You can keep browsing while Summit checks for and installs updates.";
        config.cButtons = 1;
        config.pButtons = &background;
        config.lpCallbackData = reinterpret_cast<LONG_PTR>(this);
        config.pfCallback = [](HWND dialog, UINT message, WPARAM, LPARAM, LONG_PTR data) -> HRESULT {
            if (message == TDN_CREATED)
                SendMessageW(dialog, TDM_SET_PROGRESS_BAR_MARQUEE, TRUE, 0);
            else if (message == TDN_TIMER)
                reinterpret_cast<Progress*>(data)->refresh(dialog);
            return S_OK;
        };
        return SUCCEEDED(TaskDialogIndirect(&config, nullptr, nullptr, nullptr));
    }

    static constexpr auto title = L"Summit Updates";

private:
    Phase shown { Checking };
    int position { -1 };
    TASKDIALOGCONFIG result { sizeof(result) };

    void refresh(HWND dialog)
    {
        const auto current = phase.load();
        if (current == Finished) {
            // Keep the result in the original window, including when the
            // user switched back to the browser during a long install.
            result.dwCommonButtons = TDCBF_OK_BUTTON;
            result.pszWindowTitle = title;
            result.pszMainIcon = success ? TD_INFORMATION_ICON : TD_WARNING_ICON;
            result.pszMainInstruction = heading.c_str();
            result.pszContent = detail.c_str();
            SendMessageW(dialog, TDM_NAVIGATE_PAGE, 0, reinterpret_cast<LPARAM>(&result));
            return;
        }
        if (shown != current) {
            static constexpr const wchar_t* labels[] = { L"Checking for updates…",
                L"Downloading Summit…", L"Verifying the installer…", L"Installing Summit…" };
            SendMessageW(dialog, TDM_SET_ELEMENT_TEXT, TDE_MAIN_INSTRUCTION, reinterpret_cast<LPARAM>(labels[current]));
            shown = current;
        }
        const int value = current == Downloading ? percent.load() : -1;
        if ((position < 0) != (value < 0)) {
            SendMessageW(dialog, TDM_SET_MARQUEE_PROGRESS_BAR, value < 0, 0);
            SendMessageW(dialog, TDM_SET_PROGRESS_BAR_MARQUEE, value < 0, 0);
        }
        if (value >= 0 && value != position)
            SendMessageW(dialog, TDM_SET_PROGRESS_BAR_POS, value, 0);
        position = value;
    }
};

void Require(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

std::wstring InstalledVersion()
{
    wchar_t version[32] {};
    DWORD size = sizeof version;
    if (RegGetValueW(HKEY_CURRENT_USER, registry, L"Version", RRF_RT_REG_SZ, nullptr, version, &size) != ERROR_SUCCESS)
        return {};
    return version;
}

fs::path LocalFolder()
{
    PWSTR local = nullptr;
    Require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)), "No local app data folder.");
    auto folder = fs::path(local) / L"Summit" SUMMIT_INSTANCE;
    CoTaskMemFree(local);
    return folder;
}

// The proxy of Preferences, from the profile: Summit need not be running. One
// that cannot be read ends the check, which then does not go another way.
summit::network::ProxySettings ReadProxy()
{
    const auto path = LocalFolder() / L"Profile.json";
    std::error_code error;
    if (!fs::exists(path, error) && !error) return ProxyInForce({});
    std::ifstream file(path, std::ios::binary);
    const auto profile = file ? nlohmann::json::parse(file, nullptr, false) : nlohmann::json();
    Require(profile.is_object(), "Could not read Summit’s network settings.");
    const auto network = profile.find("network");
    const auto chosen = network == profile.end() ? summit::network::ProxySettings {} : summit::network::FromJSON(*network).proxy;
    auto proxy = ProxyInForce(chosen);
    // Windows' set-up script: WinHTTP follows it.
    if (proxy.mode == "pac" && chosen.mode != "pac") proxy.mode = "system";
    return proxy;
}

using Sink = std::function<void(const char*, DWORD)>;

// The files of the release. libcurl asks for them, as for all of Summit's own
// requests. Only where Windows has no fixed proxy WinHTTP does, which follows
// Windows' set-up script.
class Source {
public:
    explicit Source(summit::network::ProxySettings settings)
        : proxy(std::move(settings))
        , session(nullptr, WinHttpCloseHandle)
        , connection(nullptr, WinHttpCloseHandle)
    {
        if (proxy.mode != "system") return;
        constexpr std::string_view agent = summit::network::kBackgroundUserAgent;
        const std::wstring userAgent(agent.begin(), agent.end());
        session.reset(WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
        Require(session && WinHttpSetTimeouts(session.get(), 15000, 15000, 30000, 60000), "Could not open WinHTTP.");
        connection.reset(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0));
        Require(connection != nullptr, "Could not connect to GitHub.");
    }

    void Get(const std::wstring& name, size_t limit, const Sink& write, Progress* progress = nullptr) const
    {
        if (connection) ThroughWindows(name, limit, write, progress);
        else ThroughProxy(name, limit, write, progress);
    }

private:
    void ThroughWindows(const std::wstring&, size_t, const Sink&, Progress*) const;
    void ThroughProxy(const std::wstring&, size_t, const Sink&, Progress*) const;

    summit::network::ProxySettings proxy;
    Internet session, connection;
};

void Source::ThroughProxy(const std::wstring& name, size_t limit, const Sink& write, Progress* progress) const
{
    struct Transfer {
        const Sink& write;
        size_t limit;
        Progress* progress;
        std::exception_ptr failure;
    } transfer { write, limit, progress, {} };
    std::string url = "https://github.com";
    for (const auto* part : { release, name.c_str() })
        for (; *part; ++part) url += static_cast<char>(*part);
    summit::network::OwnRequest request(url, [this](CURL* easy, const std::string& address, bool& proxied) {
        const auto route = summit::network::RouteFor(proxy, {}, address);
        proxied = !route.proxy.empty();
        return curl_easy_setopt(easy, CURLOPT_PROXY, route.proxy.c_str()) == CURLE_OK
            && curl_easy_setopt(easy, CURLOPT_NOPROXY, route.noProxy.c_str()) == CURLE_OK;
    });
    auto* easy = request.Handle();
    Require(easy, "Could not start the download.");
    request.Protocols("https", "https", 5);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 60L);
    request.Body(+[](char* bytes, size_t width, size_t count, void* context) -> size_t {
        auto& transfer = *static_cast<Transfer*>(context);
        const size_t n = width * count;
        try {
            Require(n <= transfer.limit, tooLarge);
            transfer.limit -= n;
            transfer.write(bytes, static_cast<DWORD>(n));
        } catch (...) {
            transfer.failure = std::current_exception();
            return CURL_WRITEFUNC_ERROR;
        }
        return n;
    }, &transfer);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, +[](void* context, curl_off_t total, curl_off_t received, curl_off_t, curl_off_t) {
        auto* progress = static_cast<Transfer*>(context)->progress;
        if (progress) progress->percent = total > 0 && received <= total ? static_cast<int>(100 * received / total) : -1;
        return 0;
    });
    const auto result = request.Perform();
    if (transfer.failure) std::rethrow_exception(transfer.failure);
    Require(result != CURLE_HTTP_RETURNED_ERROR, unavailable);
    Require(result == CURLE_OK, transfer.limit < limit ? "The update download was interrupted."
        : summit::network::RouteFor(proxy, {}, url).proxy.empty() ? "Could not connect to the Summit release on GitHub."
        : "Could not connect to the Summit release on GitHub through the proxy server.");
}

void Source::ThroughWindows(const std::wstring& name, size_t limit, const Sink& write, Progress* progress) const
{
    const auto path = release + name;
    Internet request(WinHttpOpenRequest(connection.get(), L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH), WinHttpCloseHandle);
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    Require(request && WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof redirects)
        && WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(request.get(), nullptr),
        "Could not connect to the Summit release on GitHub.");
    DWORD status = 0, size = sizeof status;
    Require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        nullptr, &status, &size, nullptr) && status == 200, unavailable);
    // Content-Length is optional and used only to display progress.
    DWORD total = 0;
    size = sizeof total;
    if (progress && !WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &total, &size, nullptr))
        total = 0;
    size_t received = 0;
    std::array<char, 65536> buffer;
    for (;;) {
        DWORD n = 0;
        Require(WinHttpReadData(request.get(), buffer.data(), buffer.size(), &n), "The update download was interrupted.");
        if (!n) break;
        Require(n <= limit, tooLarge);
        limit -= n;
        write(buffer.data(), n);
        if (progress && total) {
            received += n;
            progress->percent = received <= total ? static_cast<int>(100 * received / total) : -1;
        }
    }
}

std::string Metadata(const Source& source, const wchar_t* name)
{
    std::string data;
    source.Get(name, 16384, [&](const char* chunk, DWORD size) { data.append(chunk, size); });
    return data;
}

std::string SHA256(HANDLE file)
{
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    constexpr auto failure = "Could not check the installer.";
    Require(digest && EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr), failure);
    std::array<unsigned char, 65536> buffer;
    for (;;) {
        DWORD n = 0;
        Require(ReadFile(file, buffer.data(), buffer.size(), &n, nullptr), failure);
        if (!n) break;
        Require(EVP_DigestUpdate(digest.get(), buffer.data(), n), failure);
    }
    std::array<unsigned char, 32> hash;
    unsigned size = 0;
    Require(EVP_DigestFinal_ex(digest.get(), hash.data(), &size) && size == hash.size(), failure);
    std::string result;
    constexpr auto hex = "0123456789abcdef";
    for (unsigned char b : hash) {
        result += hex[b >> 4];
        result += hex[b & 15];
    }
    return result;
}

// Installer.nsi's exit codes. `again`: may be gone after a while.
struct Reason {
    const char* text;
    bool again;
};
Reason SetupReason(DWORD status)
{
    switch (status) {
    case 0: return { "the new version is not in place", false };
    case 1: return { "it was cancelled", false };
    case 10: return { "another setup is running", true };
    case 11: return { "Summit needs 64-bit Windows 10 or later", false };
    case 12: return { "a newer version is already installed", false };
    case 13: case 15: return { "a file could not be written", true };
    case 14: return { "the new version did not start", true };
    case 16: return { "Windows did not keep the new version's number", true };
    default: return { "it stopped", true };
    }
}

DWORD RunSetup(const fs::path& path)
{
    auto command = L"\"" + path.wstring() + L"\" /S";
    STARTUPINFOW startup { sizeof(STARTUPINFOW) };
    PROCESS_INFORMATION process {};
    Require(CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, path.parent_path().c_str(),
        &startup, &process), "Could not start Summit Setup.");
    CloseHandle(process.hThread);
    Handle setup(process.hProcess, CloseHandle);
    DWORD status = 1;
    Require(WaitForSingleObject(setup.get(), INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(setup.get(), &status),
        "Could not wait for Summit Setup.");
    return status;
}

void Install(const Source& source, const summit::WindowsInstaller& next, const fs::path& path,
    const std::wstring& current, Progress* progress)
{
    Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr), CloseHandle);
    if (file.get() == INVALID_HANDLE_VALUE) {
        file.release();
        throw std::runtime_error("Could not create the update file.");
    }
    if (progress) progress->phase = Progress::Downloading;
    source.Get(std::wstring(next.fileName.begin(), next.fileName.end()), 512 * 1024 * 1024,
        [&](const char* chunk, DWORD size) {
            DWORD written = 0;
            Require(WriteFile(file.get(), chunk, size, &written, nullptr) && written == size, "Could not save the update.");
        }, progress);
    file.reset();
    if (progress) progress->phase = Progress::Verifying;
    // Hash the bytes on disk with writes and replacement denied, and hold
    // that handle until Setup has finished.
    file.reset(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) {
        file.release();
        throw std::runtime_error("Could not reopen the update.");
    }
    Require(SHA256(file.get()) == next.sha256, "The installer does not match the signed SHA-256 checksum.");
    Require(InstalledVersion() == current, "The installation changed during the download.");
    if (progress) progress->phase = Progress::Installing;
    // Once more after a while: another program can hold a file that setup
    // writes, or another setup may be at work (#1270).
    auto status = RunSetup(path);
    if (const auto reason = SetupReason(status); reason.again) {
        Sleep(20000);
        status = RunSetup(path);
    }
    Require(status == 0 && InstalledVersion() == std::wstring(next.version.begin(), next.version.end()),
        ("Setup did not finish installing the update: " + std::string(SetupReason(status).text)
            + " (code " + std::to_string(status) + ").").c_str());
}

void Check(Progress* progress)
{
    auto current = InstalledVersion();
    Require(!current.empty(), "Install Summit before checking for updates.");
    const Source source(ReadProxy());
    const auto sums = Metadata(source, L"SHA256SUMS");
    const auto signature = Metadata(source, L"SHA256SUMS.minisig");
    std::string error;
    if (!summit::VerifyMinisign(sums, signature, summit::ReleaseSigningKeys(), error))
        throw std::runtime_error("Summit could not verify the Windows release. " + error);
    const auto next = summit::ParseWindowsInstaller(sums, std::string(current.begin(), current.end()));
    Require(next.has_value(), "The signed Windows release has an invalid filename or version.");
    if (next->newer) {
        const auto folder = LocalFolder() / L"Updates";
        fs::create_directories(folder);
        const auto path = folder / next->fileName;
        std::error_code ignored;
        fs::remove(path, ignored);
        try {
            Install(source, *next, path, current, progress);
        } catch (...) {
            fs::remove(path, ignored);
            throw;
        }
        fs::remove(path, ignored);
    }
    const auto now = std::time(nullptr);
    static_assert(sizeof(now) == sizeof(ULONGLONG));
    RegSetKeyValueW(HKEY_CURRENT_USER, registry, L"LastSuccessfulCheck", REG_QWORD, &now, sizeof now);
    if (progress) {
        auto installed = InstalledVersion();
        if (installed != SUMMIT_WVERSION) {
            progress->heading = L"Summit " + installed + L" is installed.";
            progress->detail = L"Close all Summit windows and reopen Summit to use the new version.";
        } else {
            progress->heading = L"Summit is up to date.";
            progress->detail = L"Version " + installed;
        }
        progress->success = true;
    }
}
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR arguments, int)
{
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const bool silent = !wcscmp(arguments, L"--automatic");
    Handle lock(CreateMutexW(nullptr, FALSE, L"Local\\SummitUpdate"), CloseHandle);
    const bool busy = GetLastError() == ERROR_ALREADY_EXISTS;
    try {
        Require(lock && !busy, "An update check is already running.");
        // Setup may finish after the browser exits. Keep our own DLLs
        // and the directory marker intact until a later cleanup pass.
        Handle inUse(CreateMutexW(nullptr, FALSE, L"Local\\SummitUsing-app-" SUMMIT_WVERSION), CloseHandle);
        Require(!!inUse, "Could not protect the running update client.");
        if (silent) {
            Check(nullptr);
            return 0;
        }
        Progress progress;
        std::jthread worker([&] {
            try {
                Check(&progress);
            } catch (const std::exception& error) {
                progress.heading = L"Summit could not complete the update check.";
                wchar_t text[1024] { };
                progress.detail = MultiByteToWideChar(CP_UTF8, 0, error.what(), -1, text, std::size(text))
                    ? text : L"Please try again later.";
            }
            progress.phase = Progress::Finished;
        });
        bool shown = progress.show();
        worker.join();
        if (!shown)
            MessageBoxW(nullptr, progress.detail.c_str(), progress.heading.c_str(),
                progress.success ? MB_ICONINFORMATION : MB_ICONWARNING);
        return progress.success ? 0 : 1;
    } catch (const std::exception& error) {
        if (!silent) MessageBoxA(nullptr, error.what(), "Summit Updates", MB_ICONWARNING);
        return 1;
    }
}
