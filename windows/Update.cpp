// A separate process keeps downloads, signature verification and decompression
// off the UI thread and lets a check finish if the last window closes.
#include "core/ReleaseSignature.h"
#include "core/UpdateCheck.h"
#include <windows.h>
#include <winhttp.h>
#include <shlobj.h>
#include <openssl/evp.h>
#include <array>
#include <ctime>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
constexpr auto registry = L"Software\\airOS\\Summit";
constexpr auto release = L"/airos-works/summit/releases/download/latest-windows/";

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

template<class Sink>
void Download(HINTERNET connection, const std::wstring& name, size_t limit, Sink write)
{
    const auto path = release + name;
    Internet request(WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH), WinHttpCloseHandle);
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
    Require(request && WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof redirects)
        && WinHttpSendRequest(request.get(), nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(request.get(), nullptr),
        "Could not connect to the Summit release on GitHub.");
    DWORD status = 0, size = sizeof status;
    Require(WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        nullptr, &status, &size, nullptr) && status == 200, "The Windows release is unavailable. Try again later.");
    std::array<char, 65536> buffer;
    for (;;) {
        DWORD n = 0;
        Require(WinHttpReadData(request.get(), buffer.data(), buffer.size(), &n), "The update download was interrupted.");
        if (!n) break;
        Require(n <= limit, "The update exceeds the download limit.");
        limit -= n;
        write(buffer.data(), n);
    }
}

std::string Metadata(HINTERNET connection, const wchar_t* name)
{
    std::string data;
    Download(connection, name, 16384, [&](const char* chunk, DWORD size) { data.append(chunk, size); });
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

void Install(HINTERNET connection, const summit::WindowsInstaller& next, const fs::path& path,
    const std::wstring& current)
{
    Handle file(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr), CloseHandle);
    if (file.get() == INVALID_HANDLE_VALUE) {
        file.release();
        throw std::runtime_error("Could not create the update file.");
    }
    Download(connection, std::wstring(next.fileName.begin(), next.fileName.end()), 512 * 1024 * 1024,
        [&](const char* chunk, DWORD size) {
            DWORD written = 0;
            Require(WriteFile(file.get(), chunk, size, &written, nullptr) && written == size, "Could not save the update.");
        });
    file.reset();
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
    auto command = L"\"" + path.wstring() + L"\" /S";
    STARTUPINFOW startup { sizeof(STARTUPINFOW) };
    PROCESS_INFORMATION process {};
    Require(CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, path.parent_path().c_str(),
        &startup, &process), "Could not start Summit Setup.");
    CloseHandle(process.hThread);
    Handle setup(process.hProcess, CloseHandle);
    DWORD status = 1;
    Require(WaitForSingleObject(setup.get(), INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(setup.get(), &status)
        && status == 0 && InstalledVersion() == std::wstring(next.version.begin(), next.version.end()),
        "Setup did not finish installing the update.");
}

std::string Check()
{
    auto current = InstalledVersion();
    Require(!current.empty(), "Install Summit before checking for updates.");
    Internet session(WinHttpOpen(L"Summit Windows Update/" SUMMIT_WVERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    Require(session && WinHttpSetTimeouts(session.get(), 15000, 15000, 30000, 60000), "Could not open WinHTTP.");
    Internet connection(WinHttpConnect(session.get(), L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0), WinHttpCloseHandle);
    Require(connection != nullptr, "Could not connect to GitHub.");
    const auto sums = Metadata(connection.get(), L"SHA256SUMS");
    const auto signature = Metadata(connection.get(), L"SHA256SUMS.minisig");
    std::string error;
    if (!summit::VerifyMinisign(sums, signature, summit::ReleaseSigningKeys(), error))
        throw std::runtime_error("Summit could not verify the Windows release. " + error);
    const auto next = summit::ParseWindowsInstaller(sums, std::string(current.begin(), current.end()));
    Require(next.has_value(), "The signed Windows release has an invalid filename or version.");
    if (next->newer) {
        PWSTR local = nullptr;
        Require(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)), "No local app data folder.");
        auto folder = fs::path(local) / "Summit" / "Updates";
        CoTaskMemFree(local);
        fs::create_directories(folder);
        const auto path = folder / next->fileName;
        std::error_code ignored;
        fs::remove(path, ignored);
        try {
            Install(connection.get(), *next, path, current);
        } catch (...) {
            fs::remove(path, ignored);
            throw;
        }
        fs::remove(path, ignored);
    }
    return InstalledVersion() != SUMMIT_WVERSION
        ? "A new version is installed. Close all Summit windows and reopen Summit to use it."
        : "Summit is up to date.";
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
        const auto result = Check();
        const auto now = std::time(nullptr);
        static_assert(sizeof(now) == sizeof(ULONGLONG));
        RegSetKeyValueW(HKEY_CURRENT_USER, registry, L"LastSuccessfulCheck", REG_QWORD, &now, sizeof now);
        if (!silent) MessageBoxA(nullptr, result.c_str(), "Summit Updates", MB_ICONINFORMATION);
        return 0;
    } catch (const std::exception& error) {
        if (!silent) MessageBoxA(nullptr, error.what(), "Summit Updates", MB_ICONWARNING);
        return 1;
    }
}
