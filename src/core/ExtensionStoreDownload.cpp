#include "core/ExtensionBlocklist.h"
#include "OwnConnections.h"
#include "core/ListsManifest.h"
#include "core/ExtensionStoreDownload.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionUpdateCheck.h"
#include "core/NetworkSettings.h"
#include "core/OwnRequest.h"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#ifdef _WIN32
#include <random>
#else
#include <unistd.h>
#endif

namespace summit {
namespace {
struct Transfer {
    const std::atomic<bool>& cancelled;
    FILE* file = nullptr;
    std::string text;
    size_t count = 0, limit;
    bool tooLarge = false;
    long status = 0;
};
size_t Write(char* data, size_t size, size_t count, void* context)
{
    auto& transfer = *static_cast<Transfer*>(context);
    if (transfer.cancelled) return 0;
    if (size && count > (transfer.limit - transfer.count) / size) { transfer.tooLarge = true; return 0; }
    const size_t bytes = size * count;
    // Exceptions must never unwind through libcurl's C stack.
    try {
        if (transfer.file) {
            if (std::fwrite(data, 1, bytes, transfer.file) != bytes) return 0;
        } else transfer.text.append(data, bytes);
    } catch (...) { return 0; }
    transfer.count += bytes;
    return bytes;
}
int Progress(void* context, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
    return static_cast<Transfer*>(context)->cancelled ? 1 : 0;
}
void Get(const std::string& url, Transfer& transfer)
{
    // Store downloads and update checks are Summit's own requests (#417).
    auto request = network::OwnRequest::Update(url);
    auto* handle = request.Handle();
    if (!handle) throw std::runtime_error("Could not start the extension download.");
    request.Protocols("https", "https", 8);
    request.Body(Write, &transfer);
    request.TimeLimit(std::chrono::seconds(180));
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Progress);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    const auto result = request.Perform();
    const long status = request.Status();
    transfer.status = status;
    if (transfer.cancelled) throw std::runtime_error("Installation cancelled.");
    if (transfer.tooLarge) throw std::runtime_error("The store response exceeds the extension size limit.");
    if (result == CURLE_COULDNT_RESOLVE_PROXY && network::HasUpdateCurlHook()) throw std::runtime_error("Waiting for Tor to connect.");
    if (result != CURLE_OK) throw std::runtime_error(std::string("The download failed: ") + request.Error());
    if (status != 200 || !transfer.count) throw std::runtime_error("The store did not provide an extension package.");
}
struct TemporaryDirectory {
    std::filesystem::path path;
    ~TemporaryDirectory() { if (!path.empty()) { std::error_code ignored; std::filesystem::remove_all(path, ignored); } }
};
// A new folder under root, which only this download uses.
std::filesystem::path NewDirectory(const std::filesystem::path& root)
{
#ifdef _WIN32
    // The profile's folder is the user's alone, and this one inherits that.
    std::random_device random;
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto path = root / ("store-" + std::to_string(random()) + std::to_string(random()));
        if (std::filesystem::create_directory(path)) return path;
    }
    throw std::runtime_error("Could not make a folder for the download.");
#else
    auto pattern = (root / "store-XXXXXX").string();
    if (!mkdtemp(pattern.data())) throw std::runtime_error(std::strerror(errno));
    return pattern;
#endif
}
FILE* OpenNew(const std::filesystem::path& path)
{
#ifdef _WIN32
    return _wfopen(path.c_str(), L"w+b");
#else
    return std::fopen(path.c_str(), "w+b");
#endif
}
std::string SHA256(FILE* file)
{
    std::rewind(file);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!digest || EVP_DigestInit_ex(digest.get(), EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("Could not check the extension hash.");
    std::array<unsigned char, 65536> bytes;
    while (size_t count = std::fread(bytes.data(), 1, bytes.size(), file))
        if (EVP_DigestUpdate(digest.get(), bytes.data(), count) != 1) throw std::runtime_error("Could not check the extension hash.");
    if (std::ferror(file)) throw std::runtime_error("Could not read the downloaded package.");
    std::array<unsigned char, EVP_MAX_MD_SIZE> hash;
    unsigned length = 0;
    if (EVP_DigestFinal_ex(digest.get(), hash.data(), &length) != 1 || length != 32)
        throw std::runtime_error("Could not check the extension hash.");
    std::string result = "sha256:";
    for (unsigned i = 0; i < length; ++i) {
        result += "0123456789abcdef"[hash[i] >> 4];
        result += "0123456789abcdef"[hash[i] & 15];
    }
    return result;
}
}
std::unique_ptr<StagedExtensionPackage> DownloadStoreExtension(const ExtensionStoreItem& item,
    const std::filesystem::path& temporaryRoot, const ExtensionCatalog& catalog, const std::atomic<bool>& cancelled,
    std::string& expectedIdentity, std::string& error)
{
    try {
        if (cancelled) throw std::runtime_error("Installation cancelled.");
        auto packageURL = item.requestURL;
        std::string hash;
        uint64_t expectedSize = 0;
        if (item.store == ExtensionStoreItem::Store::Firefox) {
            Transfer metadata { cancelled, nullptr, {}, 0, 2 * 1024 * 1024 };
            Get(item.requestURL, metadata);
            const auto addon = nlohmann::json::parse(metadata.text);
            if (addon.at("type") != "extension" || addon.value("is_disabled", false))
                throw std::runtime_error("This store item is not an available browser extension.");
            const auto& file = addon.at("current_version").at("file");
            if (file.at("status") != "public") throw std::runtime_error("This extension version is not publicly available.");
            packageURL = file.at("url").get<std::string>();
            constexpr std::string_view prefix = "https://addons.mozilla.org/firefox/downloads/file/";
            if (packageURL.compare(0, prefix.size(), prefix) != 0)
                throw std::runtime_error("Mozilla returned an unexpected package address.");
            expectedIdentity = addon.at("guid").get<std::string>();
            hash = file.at("hash").get<std::string>();
            expectedSize = file.at("size").get<uint64_t>();
            if (hash.size() != 71 || hash.compare(0, 7, "sha256:") != 0 || !expectedSize || expectedSize > 128 * 1024 * 1024)
                throw std::runtime_error("Mozilla returned invalid package verification data.");
        } else expectedIdentity = item.identifier;
        std::filesystem::create_directories(temporaryRoot);
        TemporaryDirectory temporary { NewDirectory(temporaryRoot) };
        const auto archive = temporary.path / (item.store == ExtensionStoreItem::Store::Chrome ? "extension.crx" : "extension.xpi");
        std::unique_ptr<FILE, decltype(&std::fclose)> file(OpenNew(archive), std::fclose);
        if (!file) throw std::runtime_error(std::strerror(errno));
        Transfer package { cancelled, file.get(), {}, 0, 128 * 1024 * 1024 };
        Get(packageURL, package);
        if (std::fflush(file.get())) throw std::runtime_error("Could not save the downloaded extension.");
        if (!hash.empty() && (package.count != expectedSize || SHA256(file.get()) != hash))
            throw std::runtime_error("The extension did not match Mozilla's published size and SHA-256 hash.");
        if (cancelled) throw std::runtime_error("Installation cancelled.");
        file.reset();
        return catalog.Stage(archive, error);
    } catch (const std::exception& exception) {
        error = exception.what();
        return nullptr;
    }
}

bool ResolveFirefoxStoreItem(const ExtensionStoreItem& item, std::string& identifier, std::string& name, bool& extension,
    std::string& error)
{
    static const std::atomic<bool> never { false };
    try {
        if (item.store != ExtensionStoreItem::Store::Firefox) throw std::runtime_error("Not a Firefox Add-ons item.");
        Transfer metadata { never, nullptr, {}, 0, 2 * 1024 * 1024 };
        Get(item.requestURL + "?lang=en-US", metadata);
        const auto addon = nlohmann::json::parse(metadata.text);
        identifier = addon.at("guid").get<std::string>();
        extension = addon.value("type", "") == "extension";
        name = FirefoxTranslatedText(addon.at("name"));
        return !identifier.empty();
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool FetchExtensionBlocklist(const std::filesystem::path& root, const std::atomic<bool>& cancelled,
    std::string& text, std::string& error)
{
    // Summit's own connections (#625).
    if (!OwnConnectionAllowed("extension-blocklist")) {
        error = OwnConnectionOffText("extension-blocklist");
        return false;
    }
    const auto url = ExtensionBlocklistURL();
    if (url == kExtensionBlocklistURL) {
        ListMirror mirror(root);
        auto body = mirror.Get("extensions", [&](const auto& address) -> std::optional<std::string> {
            std::string result, reason;
            if (!FetchStoreText(address, 8u << 20, cancelled, result, reason)) return {};
            return result;
        }, std::time(nullptr), error, url);
        if (body) {
            text = std::move(*body);
            return true;
        }
        if (!error.empty()) return false;
    }
    return FetchStoreText(url, 8u << 20, cancelled, text, error);
}

bool FetchStoreText(const std::string& url, size_t limit, const std::atomic<bool>& cancelled, std::string& text,
    std::string& error, long* status)
{
    Transfer transfer { cancelled, nullptr, {}, 0, limit };
    try {
        Get(url, transfer);
        text = std::move(transfer.text);
        if (status) *status = transfer.status;
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        if (status) *status = transfer.status;
        return false;
    }
}

bool FetchVerifiedPackage(const std::string& url, const std::filesystem::path& temporary, size_t limit,
    const std::string& expectedSHA256, const std::atomic<bool>& cancelled)
{
    if (cancelled || expectedSHA256.size() != 64)
        return false;
    try {
        std::unique_ptr<FILE, decltype(&std::fclose)> file(OpenNew(temporary), std::fclose);
        if (!file)
            return false;
        Transfer transfer { cancelled, file.get(), {}, 0, limit };
        Get(url, transfer);
        return !cancelled && !std::fflush(file.get()) && SHA256(file.get()) == "sha256:" + expectedSHA256;
    } catch (const std::exception&) {
        return false;
    }
}

void CheckExtensionStoreUpdate(ExtensionUpdateCheck& check, const ExtensionCatalog& catalog, const std::filesystem::path& downloadRoot,
    const std::atomic<bool>& cancelled)
{
    std::string text, error, expected;
    long status = 0;
    if (check.source == "chrome") {
        if (!FetchStoreText(ChromeUpdateCheckURL(check.identifier), 256 * 1024, cancelled, text, error))
            check.error = error;
        else {
            check.verdict = ChromeUpdateCheckVerdict(text, check.identifier);
            if (auto version = ChromeUpdateCheckVersion(text, check.identifier))
                check.newVersion = *version;
        }
    } else if (check.source == "firefox") {
        if (!FetchStoreText(FirefoxAddonURL(check.identifier), 2 * 1024 * 1024, cancelled, text, error, &status)) {
            if (status == 404) {
                check.unlisted = true;
                check.verdict = "removed";
            } else
                check.error = "Firefox Add-ons did not answer (" + error + ")";
        } else {
            try {
                const auto addon = nlohmann::json::parse(text);
                if (addon.at("guid").get<std::string>() != check.identifier)
                    check.error = "Firefox Add-ons answered for another add-on";
                else if (addon.value("is_disabled", false) || addon.value("status", std::string()) == "disabled")
                    check.verdict = "disabled";
                else
                    check.newVersion = addon.at("current_version").at("version").get<std::string>();
            } catch (const std::exception&) {
                check.error = "Firefox Add-ons sent an answer Summit cannot read";
            }
        }
    } else {
        check.error = "it does not come from the Chrome Web Store or Firefox Add-ons";
        return;
    }
    if (!check.error.empty() || check.newVersion.empty() || CompareExtensionVersions(check.newVersion, check.version) <= 0) {
        check.newVersion.clear();
        return;
    }
    const bool chrome = check.source == "chrome";
    ExtensionStoreItem item { chrome ? ExtensionStoreItem::Store::Chrome : ExtensionStoreItem::Store::Firefox, check.identifier,
        chrome ? "https://clients2.google.com/service/update2/crx?response=redirect&prodversion=130.0&acceptformat=crx3&x=id%3D"
                + check.identifier + "%26uc"
               : FirefoxAddonURL(check.identifier) };
    check.package = DownloadStoreExtension(item, downloadRoot, catalog, cancelled, expected, error);
    if (!check.package)
        check.error = error.empty() ? "the new version could not be downloaded" : error;
    else if (expected != check.identifier) {
        check.package.reset();
        check.error = "The store's package is for another extension";
    }
}
}
