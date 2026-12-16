#include "core/ExtensionBlocklist.h"
#include "core/ListsManifest.h"
#include "core/ExtensionStoreDownload.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionUpdateCheck.h"
#include "core/NetworkSettings.h"
#include <curl/curl.h>
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <unistd.h>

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
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) throw std::runtime_error("Could not start the extension download.");
    auto* handle = curl.get();
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    summit::network::ApplyToCurl(handle, url);
    // Store downloads and update checks are Summit's own requests (#417):
    // the same generic user agent and TLS 1.2 at least, on every port (the
    // hook above sets them on air/OS only).
    curl_easy_setopt(handle, CURLOPT_USERAGENT, summit::network::kBackgroundUserAgent);
    curl_easy_setopt(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 180L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
#ifdef __ANDROID__
    // Android's trusted roots (libcurl has no default there): the updatable
    // Conscrypt copy (Android 14 and later), else the system's.
    curl_easy_setopt(handle, CURLOPT_CAPATH, access("/apex/com.android.conscrypt/cacerts", R_OK) == 0
        ? "/apex/com.android.conscrypt/cacerts" : "/system/etc/security/cacerts");
#elif defined(SUMMIT_LINUX_DESKTOP)
    // Summit for Linux links its own libcurl, built without a bundle path:
    // the distribution's trusted roots (Debian and Ubuntu, Fedora, openSUSE).
    for (const char* bundle : {"/etc/ssl/certs/ca-certificates.crt", "/etc/pki/tls/certs/ca-bundle.crt",
             "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem"}) {
        if (access(bundle, R_OK) == 0) {
            curl_easy_setopt(handle, CURLOPT_CAINFO, bundle);
            break;
        }
    }
#endif
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Write);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
    curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Progress);
    curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
    curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
    const auto result = curl_easy_perform(handle);
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    transfer.status = status;
    if (transfer.cancelled) throw std::runtime_error("Installation cancelled.");
    if (transfer.tooLarge) throw std::runtime_error("The store response exceeds the extension size limit.");
    if (result != CURLE_OK) throw std::runtime_error(std::string("The extension could not be downloaded: ") + curl_easy_strerror(result));
    if (status != 200 || !transfer.count) throw std::runtime_error("The store did not provide an extension package.");
}
struct TemporaryDirectory {
    std::filesystem::path path;
    ~TemporaryDirectory() { if (!path.empty()) { std::error_code ignored; std::filesystem::remove_all(path, ignored); } }
};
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
        auto pattern = (temporaryRoot / "store-XXXXXX").string();
        if (!mkdtemp(pattern.data())) throw std::runtime_error(std::strerror(errno));
        TemporaryDirectory temporary { pattern };
        const auto archive = temporary.path / (item.store == ExtensionStoreItem::Store::Chrome ? "extension.crx" : "extension.xpi");
        std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(archive.c_str(), "w+b"), std::fclose);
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
        // A translated field: one string, or one per language.
        const auto& names = addon.at("name");
        if (names.is_string()) name = names.get<std::string>();
        else if (names.is_object() && names.contains("en-US") && names["en-US"].is_string()) name = names["en-US"].get<std::string>();
        else if (names.is_object() && !names.empty() && names.begin()->is_string()) name = names.begin()->get<std::string>();
        return !identifier.empty();
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool FetchExtensionBlocklist(const std::filesystem::path& root, const std::atomic<bool>& cancelled,
    std::string& text, std::string& error)
{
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
        std::unique_ptr<FILE, decltype(&std::fclose)> file(std::fopen(temporary.c_str(), "w+b"), std::fclose);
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
        if (!FetchStoreText(ChromeUpdateCheckURL(check.identifier, check.version), 256 * 1024, cancelled, text, error))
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
