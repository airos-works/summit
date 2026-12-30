#include "ExtensionCatalog.h"
#include "ExtensionPackage.h"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <fcntl.h>
#include <fstream>
#include <limits>
#include <set>
#include <stdexcept>
#ifdef _WIN32
#include "Profile.h"
#include <random>
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace summit {
namespace fs = std::filesystem;
using nlohmann::json;
namespace {
constexpr size_t catalogLimit = 4 * 1024 * 1024;
constexpr uint64_t archiveLimit = 128 * 1024 * 1024;
constexpr uint64_t expandedLimit = 256 * 1024 * 1024;
bool alphaNumeric(unsigned char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}
std::string storageKey(std::string value)
{
#ifdef _WIN32
    for (auto& c : value)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
#endif
    return value;
}
bool identifierValid(const std::string& value)
{
#ifdef _WIN32
    auto stem = storageKey(value.substr(0, value.find('.')));
    if ((!value.empty() && value.back() == '.') || stem == "con" || stem == "nul" || stem == "aux" || stem == "prn"
        || (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0)
            && stem.back() >= '0' && stem.back() <= '9'))
        return false;
#endif
    return !value.empty() && value.size() <= 255 && value != "." && value != ".."
        && std::all_of(value.begin(), value.end(), [](unsigned char c) {
            return alphaNumeric(c) || c == '.' || c == '-' || c == '_' || c == '@' || c == '{' || c == '}';
        });
}
bool packageValid(const std::string& value)
{
    return value.size() == 10 && value.compare(0, 4, "pkg-") == 0
        && std::all_of(value.begin() + 4, value.end(), alphaNumeric);
}
bool textValid(const std::string& value)
{
    return !value.empty() && value.size() <= 4096 && value.find('\0') == std::string::npos;
}
void validate(const InstalledExtension& entry)
{
    if (!identifierValid(entry.identifier) || !textValid(entry.name) || !textValid(entry.version)
        || !packageValid(entry.package) || entry.fingerprint.size() != 64
        || !std::all_of(entry.fingerprint.begin(), entry.fingerprint.end(), [](unsigned char c) {
            // WebKit's native digest formatter returns uppercase hexadecimal.
            // Retain the exact SDK value because approval compares it verbatim.
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
        })
        || (entry.source != "" && entry.source != "chrome" && entry.source != "firefox")
        || entry.updateURL.size() > 4096 || entry.updateURL.find('\0') != std::string::npos
        || entry.uninstallURL.size() > 4096 || entry.uninstallURL.find('\0') != std::string::npos
        || entry.blockReason.size() > 4096 || entry.blockReason.find('\0') != std::string::npos
        || entry.updated < 0 || entry.checked < 0 || entry.permissions.size() > 4096 || entry.origins.size() > 4096
        || !std::all_of(entry.permissions.begin(), entry.permissions.end(), textValid)
        || !std::all_of(entry.origins.begin(), entry.origins.end(), textValid))
        throw std::runtime_error("Invalid installed extension record");
}
#ifdef _WIN32
void privateDirectory(const fs::path& path)
{
    // Inherit the current user's LocalAppData ACL. Never redirect the
    // installation through a junction in the profile.
    fs::create_directory(path);
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw std::runtime_error("Invalid extension storage directory");
}

fs::path packageDirectory(const fs::path& packages)
{
    std::random_device random;
    constexpr char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz";
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        std::string name = "pkg-";
        for (unsigned i = 0; i < 6; ++i)
            name += alphabet[random() % (sizeof(alphabet) - 1)];
        auto path = packages / name;
        if (CreateDirectoryW(path.c_str(), nullptr))
            return path;
        DWORD error = GetLastError();
        if (error != ERROR_ALREADY_EXISTS)
            throw std::system_error(error, std::system_category());
    }
    throw std::runtime_error("Could not reserve a new extension directory");
}

class File {
public:
    File(const fs::path& path, bool create)
        : handle(CreateFileW(path.c_str(), create ? GENERIC_WRITE : GENERIC_READ, create ? 0 : FILE_SHARE_READ,
            nullptr, create ? CREATE_NEW : OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr))
    {
        if (handle == INVALID_HANDLE_VALUE)
            throw std::system_error(GetLastError(), std::system_category());
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { CloseHandle(handle); }

    // Hold a read-only, non-writable handle for the whole import. Check
    // both the original length and the bytes read against the same bound.
    template<class Consume> void Read(uint64_t limit, Consume consume)
    {
        BY_HANDLE_FILE_INFORMATION info;
        if (GetFileType(handle) != FILE_TYPE_DISK || !GetFileInformationByHandle(handle, &info)
            || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
            throw std::runtime_error("Select a regular extension file");
        uint64_t remaining = (uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        if (remaining > limit) throw std::runtime_error("Extension file exceeds its size limit");
        std::array<char, 65536> buffer;
        for (;;) {
            DWORD count = 0;
            if (!ReadFile(handle, buffer.data(), DWORD(buffer.size()), &count, nullptr) || count > remaining)
                throw std::runtime_error("Could not read extension file");
            if (!count) break;
            consume(buffer.data(), count);
            remaining -= count;
        }
        if (remaining) throw std::runtime_error("Incomplete extension file");
    }
    HANDLE handle;
};
#else
void privateDirectory(const fs::path& path)
{
    if (::mkdir(path.c_str(), 0700) && errno != EEXIST)
        throw std::runtime_error(std::strerror(errno));
    if (fs::symlink_status(path).type() != fs::file_type::directory)
        throw std::runtime_error("Extension storage is not a directory");
}
class Descriptor {
public:
    explicit Descriptor(int value) : fValue(value) { }
    Descriptor(const Descriptor&) = delete;
    Descriptor& operator=(const Descriptor&) = delete;
    ~Descriptor() { if (fValue >= 0) ::close(fValue); }
    int Get() const { return fValue; }
    void Close()
    {
        int value = fValue;
        fValue = -1;
        if (::close(value)) throw std::runtime_error(std::strerror(errno));
    }
private:
    int fValue;
};
void writeAll(int descriptor, const char* bytes, size_t size)
{
    while (size) {
        auto count = ::write(descriptor, bytes, size);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) throw std::runtime_error(std::strerror(errno));
        bytes += count;
        size -= count;
    }
}
void copyFile(const fs::path& source, const fs::path& target, uint64_t limit, uint64_t& total)
{
    Descriptor input(::open(source.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    struct stat status { };
    if (input.Get() < 0 || ::fstat(input.Get(), &status) || !S_ISREG(status.st_mode)
        || status.st_size < 0 || static_cast<uint64_t>(status.st_size) > limit)
        throw std::runtime_error("Extension input is not a regular file within the import size limit");
    Descriptor output(::open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (output.Get() < 0) throw std::runtime_error(std::strerror(errno));
    std::array<char, 65536> buffer;
    uint64_t copied = 0;
    for (;;) {
        auto count = ::read(input.Get(), buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw std::runtime_error(std::strerror(errno));
        if (!count) break;
        if (static_cast<uint64_t>(count) > limit - copied
            || static_cast<uint64_t>(count) > expandedLimit - total)
            throw std::runtime_error("Extension import exceeds its size limit");
        writeAll(output.Get(), buffer.data(), count);
        copied += count;
        total += count;
    }
    if (::fsync(output.Get())) throw std::runtime_error(std::strerror(errno));
    output.Close();
}
void copyDirectory(const fs::path& source, const fs::path& target, unsigned depth, unsigned& entries, uint64_t& total)
{
    if (depth > 32) throw std::runtime_error("Extension directory nesting is too deep");
    privateDirectory(target);
    for (const auto& item : fs::directory_iterator(source)) {
        if (++entries > 10000) throw std::runtime_error("Extension contains too many files");
        auto destination = target / item.path().filename();
        auto type = item.symlink_status().type();
        if (type == fs::file_type::directory)
            copyDirectory(item.path(), destination, depth + 1, entries, total);
        else if (type == fs::file_type::regular)
            copyFile(item.path(), destination, 64 * 1024 * 1024, total);
        else if (type == fs::file_type::symlink) {
            // Preserve links without reading their targets. WebKit preparation
            // validates containment and materializes accepted package links.
            fs::create_symlink(fs::read_symlink(item.path()), destination);
        } else
            throw std::runtime_error("Extension contains an unsupported filesystem entry");
    }
}
#endif
}

#ifdef _WIN32
// Keep all readers, including the store proof check, on the same snapshot
// until consent has been committed to disk or the import is cancelled.
struct StagedExtensionPackage::HeldArchive final : File {
    explicit HeldArchive(const fs::path& path) : File(path, false) { }
};
#endif
StagedExtensionPackage::StagedExtensionPackage(fs::path directory)
    : fDirectory(std::move(directory)), fPath(fDirectory / "package") { }
StagedExtensionPackage::~StagedExtensionPackage()
{
#ifdef _WIN32
    fArchive.reset();
#endif
    if (!fInstalled) {
        std::error_code ignored;
        fs::remove_all(fDirectory, ignored);
    }
}
ExtensionCatalog::ExtensionCatalog(fs::path root)
    : fRoot(fs::absolute(std::move(root)).lexically_normal()) { }

void InstalledExtension::ReadPrivateBrowsingMode(const fs::path& packagePath)
{
    restrictPrivateBrowsing = ExtensionExcludesPrivateBrowsing(packagePath, identifier).value_or(restrictPrivateBrowsing.value_or(false));
    if (*restrictPrivateBrowsing)
        allowPrivateBrowsing = false;
}

bool ExtensionCatalog::Load(std::vector<InstalledExtension>& result, std::string& error) const
{
    error.clear();
    try {
        auto path = fRoot / "catalog.json";
        auto type = fs::symlink_status(path).type();
        if (type == fs::file_type::not_found) { result.clear(); return true; }
        if (type != fs::file_type::regular)
            throw std::runtime_error("Invalid extension catalog file");
#ifdef _WIN32
        std::string bytes;
        File(path, false).Read(catalogLimit, [&](const char* data, DWORD count) { bytes.append(data, count); });
#else
        Descriptor input(::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
        struct stat status { };
        if (input.Get() < 0 || ::fstat(input.Get(), &status) || !S_ISREG(status.st_mode)
            || status.st_size < 0 || static_cast<uint64_t>(status.st_size) > catalogLimit)
            throw std::runtime_error("Invalid extension catalog file");
        std::string bytes;
        std::array<char, 16384> buffer;
        for (;;) {
            auto count = ::read(input.Get(), buffer.data(), buffer.size());
            if (count < 0 && errno == EINTR) continue;
            if (count < 0) throw std::runtime_error(std::strerror(errno));
            if (!count) break;
            if (static_cast<size_t>(count) > catalogLimit - bytes.size())
                throw std::runtime_error("Extension catalog is too large");
            bytes.append(buffer.data(), count);
        }
#endif
        auto data = json::parse(bytes);
        if (data.at("format") != 1 || !data.at("extensions").is_array() || data.at("extensions").size() > 256)
            throw std::runtime_error("Unsupported extension catalog format");
        std::vector<InstalledExtension> entries;
        std::set<std::string> identities, packages;
        std::set<uint64_t> orders;
        const auto& items = data.at("extensions");
        const bool hasOrder = !items.empty() && items.front().contains("installation_order");
        for (const auto& item : items) {
            InstalledExtension entry;
            entry.identifier = item.at("identifier");
            entry.name = item.at("name");
            entry.version = item.at("version");
            entry.fingerprint = item.at("fingerprint");
            entry.package = item.at("package");
            entry.enabled = item.at("enabled");
            if (item.contains("declares_startup_page")) entry.declaresStartupPage = item.at("declares_startup_page").get<bool>();
            entry.allowFileURLs = item.at("allow_file_urls");
            entry.allowPrivateBrowsing = item.at("allow_private_browsing");
            if (item.contains("installation_order") != hasOrder)
                throw std::runtime_error("Incomplete extension installation order metadata");
            if (hasOrder) {
                const auto& order = item.at("installation_order");
                if (!order.is_number_unsigned() || !order.get<uint64_t>())
                    throw std::runtime_error("Invalid extension installation order");
                entry.installationOrder = order.get<uint64_t>();
            } else {
                // Legacy catalogs append installations and preserve their order.
                // Migrate in memory; a read alone must not rewrite the catalog.
                entry.installationOrder = entries.size() + 1;
            }
            // Update details came later; older catalogs have none.
            entry.source = item.value("source", "");
            entry.unpacked = item.value("unpacked", false);
            entry.updateURL = item.value("update_url", "");
            entry.autoUpdate = item.value("auto_update", true);
            entry.updated = item.value("updated", int64_t(0));
            entry.checked = item.value("checked", int64_t(0));
            entry.permissions = item.value("permissions", std::vector<std::string>());
            entry.origins = item.value("origins", std::vector<std::string>());
            entry.uninstallURL = item.value("uninstall_url", "");
            entry.blockReason = item.value("block_reason", "");
            entry.blockOverridden = item.value("block_overridden", false);
            validate(entry);
            if (item.contains("excludes_private_browsing")) {
                entry.restrictPrivateBrowsing = item.at("excludes_private_browsing").get<bool>();
                if (*entry.restrictPrivateBrowsing)
                    entry.allowPrivateBrowsing = false;
            } else {
                // Older catalogs excluded all split backgrounds. Keep their grant off
                // while checking whether this installation now supports private access.
                if (item.value("restrict_private_browsing", false)) {
                    entry.restrictPrivateBrowsing = true;
                    entry.allowPrivateBrowsing = false;
                }
                entry.ReadPrivateBrowsingMode(PackagePath(entry));
            }
            if (!identities.insert(storageKey(entry.identifier)).second || !packages.insert(storageKey(entry.package)).second
                || !orders.insert(entry.installationOrder).second)
                throw std::runtime_error("Duplicate extension catalog entry");
            entries.push_back(std::move(entry));
        }
        result = std::move(entries);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

uint64_t ExtensionCatalog::NextInstallationOrder(const std::vector<InstalledExtension>& entries)
{
    uint64_t latest = 0;
    for (const auto& entry : entries) latest = std::max(latest, entry.installationOrder);
    if (latest == std::numeric_limits<uint64_t>::max())
        throw std::runtime_error("Extension installation order is exhausted");
    return latest + 1;
}

bool ExtensionCatalog::Save(const std::vector<InstalledExtension>& entries, std::string& error) const
{
#ifndef _WIN32
    std::string temporary;
#endif
    error.clear();
    try {
        if (entries.size() > 256) throw std::runtime_error("Too many installed extensions");
        json items = json::array();
        std::set<uint64_t> orders;
        for (const auto& entry : entries) {
            validate(entry);
            if (!entry.installationOrder || !orders.insert(entry.installationOrder).second)
                throw std::runtime_error("Invalid extension installation order");
            items.push_back({{"identifier", entry.identifier}, {"name", entry.name}, {"version", entry.version},
                {"fingerprint", entry.fingerprint}, {"package", entry.package}, {"enabled", entry.enabled},
                {"allow_file_urls", entry.allowFileURLs}, {"allow_private_browsing", entry.allowPrivateBrowsing},
                {"installation_order", entry.installationOrder}, {"source", entry.source}, {"update_url", entry.updateURL},
                {"auto_update", entry.autoUpdate}, {"updated", entry.updated}, {"checked", entry.checked},
                {"permissions", entry.permissions}, {"origins", entry.origins}, {"uninstall_url", entry.uninstallURL}, {"unpacked", entry.unpacked},
                {"block_reason", entry.blockReason}, {"block_overridden", entry.blockOverridden}});
            if (entry.declaresStartupPage.has_value()) items.back()["declares_startup_page"] = *entry.declaresStartupPage;
            if (entry.restrictPrivateBrowsing.has_value()) items.back()["excludes_private_browsing"] = *entry.restrictPrivateBrowsing;
        }
        auto data = json{{"format", 1}, {"extensions", std::move(items)}}.dump(2);
        if (data.size() > catalogLimit) throw std::runtime_error("Extension catalog is too large");
        privateDirectory(fRoot);
#ifdef _WIN32
        WriteProfileFile(fRoot / "catalog.json", data);
#else
        temporary = (fRoot / "catalog-XXXXXX").string();
        Descriptor output(::mkstemp(temporary.data()));
        if (output.Get() < 0) throw std::runtime_error(std::strerror(errno));
        writeAll(output.Get(), data.data(), data.size());
        if (::fsync(output.Get())) throw std::runtime_error(std::strerror(errno));
        output.Close();
        if (::rename(temporary.c_str(), (fRoot / "catalog.json").c_str()))
            throw std::runtime_error(std::strerror(errno));
#endif
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
#ifndef _WIN32
        if (!temporary.empty()) ::unlink(temporary.c_str());
#endif
        return false;
    }
}

std::unique_ptr<StagedExtensionPackage> ExtensionCatalog::Stage(const fs::path& chosen, std::string& error) const
{
    error.clear();
    try {
#ifdef _WIN32
        // Windows accepts archives only. Keep the exact signed bytes for
        // preparation, confirmation and subsequent fingerprint checks.
        File input(chosen, false);
        privateDirectory(fRoot);
        privateDirectory(fRoot / "packages");
        auto directory = packageDirectory(fRoot / "packages");
        auto staged = std::unique_ptr<StagedExtensionPackage>(new StagedExtensionPackage(directory));
        {
            File output(staged->Path(), true);
            input.Read(archiveLimit, [&](const char* bytes, DWORD length) {
                DWORD written = 0;
                if (!WriteFile(output.handle, bytes, length, &written, nullptr) || written != length)
                    throw std::runtime_error("Could not stage the extension");
            });
            if (!FlushFileBuffers(output.handle))
                throw std::system_error(GetLastError(), std::system_category());
        }
        staged->fArchive = std::make_unique<StagedExtensionPackage::HeldArchive>(staged->Path());
#else
        // A Safari extension's app or .appex: the web extension inside it.
        const auto source = SafariWebExtensionResources(chosen).value_or(chosen);
        auto type = fs::symlink_status(source).type();
        if (type != fs::file_type::regular && type != fs::file_type::directory)
            throw std::runtime_error("Select an extension archive or directory");
        if (type == fs::file_type::directory) {
            auto relative = fs::weakly_canonical(fRoot).lexically_relative(fs::canonical(source));
            if (!relative.empty() && *relative.begin() != "..")
                throw std::runtime_error("Extension storage cannot be imported into itself");
        }
        privateDirectory(fRoot);
        privateDirectory(fRoot / "packages");
        auto directory = (fRoot / "packages/pkg-XXXXXX").string();
        if (!::mkdtemp(directory.data())) throw std::runtime_error(std::strerror(errno));
        auto staged = std::unique_ptr<StagedExtensionPackage>(new StagedExtensionPackage(directory));
        uint64_t total = 0;
        // A Safari extension's app as an archive (a zipped .app, an .ipa):
        // its web extension, unpacked.
        if (type == fs::file_type::regular) {
            if (auto folder = SafariWebExtensionArchiveFolder(source))
                ExtractArchiveFolder(source, *folder, staged->Path(), expandedLimit);
            else
                copyFile(source, staged->Path(), archiveLimit, total);
        }
        else {
            unsigned entries = 0;
            copyDirectory(source, staged->Path(), 0, entries, total);
        }
#endif
        return staged;
    } catch (const std::exception& exception) {
        error = exception.what();
        return nullptr;
    }
}

static std::optional<bool> declaresStartupPage(const fs::path& package)
{
    auto data = ReadExtensionPackageFile(package, "manifest.json", 1024 * 1024);
    if (!data) return std::nullopt;
    const auto manifest = json::parse(*data, nullptr, false, true);
    if (!manifest.is_object()) return std::nullopt;
    auto settings = manifest.find("chrome_settings_overrides");
    if (settings == manifest.end() || !settings->is_object()) return false;
    auto pages = settings->find("startup_pages");
    return pages != settings->end() && pages->is_array() && !pages->empty();
}

// WKWebExtension's folder API doesn't supply a digest. Hash the staged copy,
// never the original selection. Lengths separate a path from its contents and
// from the next file, and UTF-8 sorting makes directory order irrelevant.
std::string ExtensionCatalog::UnpackedFingerprint(const fs::path& root)
{
    if (!fs::is_directory(fs::symlink_status(root)))
        throw std::runtime_error("The extension must be an unpacked directory.");
    std::vector<fs::path> files;
    unsigned count = 0;
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        if (++count > 10000 || it.depth() > 32) throw std::runtime_error("Extension directory exceeds its limits.");
        const auto type = it->symlink_status().type();
        if (type == fs::file_type::directory) continue;
        if (type != fs::file_type::regular) throw std::runtime_error("Only ordinary extension files are supported.");
        files.push_back(it->path().lexically_relative(root));
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return a.generic_u8string() < b.generic_u8string();
    });
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!hash || EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("Could not start the extension hash.");
    auto append = [&](const void* data, size_t length) {
        if (EVP_DigestUpdate(hash.get(), data, length) != 1) throw std::runtime_error("Could not hash the extension.");
    };
    auto length = [&](uint64_t size) {
        std::array<unsigned char, 8> bytes;
        for (auto& byte : bytes) {
            byte = static_cast<unsigned char>(size);
            size >>= 8;
        }
        append(bytes.data(), bytes.size());
    };
    std::array<char, 65536> buffer;
    uint64_t total = 0;
    for (const auto& relative : files) {
        auto name = relative.generic_u8string();
        auto path = root / relative;
        auto size = fs::file_size(path);
        if (size > 64 * 1024 * 1024 || size > expandedLimit - total)
            throw std::runtime_error("Extension exceeds its size limit.");
        total += size;
        length(name.size());
        append(name.data(), name.size());
        length(size);
        std::ifstream input(path, std::ios::binary);
        if (!input) throw std::runtime_error("Could not open an extension file.");
        while (size) {
            auto chunk = static_cast<std::streamsize>(std::min<uintmax_t>(size, buffer.size()));
            if (!input.read(buffer.data(), chunk)) throw std::runtime_error("Could not read an extension file.");
            append(buffer.data(), static_cast<size_t>(chunk));
            size -= static_cast<uintmax_t>(chunk);
        }
        if (input.peek() != std::char_traits<char>::eof() || input.bad())
            throw std::runtime_error("The extension changed while being read.");
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest;
    unsigned size = 0;
    if (EVP_DigestFinal_ex(hash.get(), digest.data(), &size) != 1 || size != 32)
        throw std::runtime_error("Could not finish the extension hash.");
    std::string result;
    for (unsigned i = 0; i < size; ++i) {
        result += "0123456789abcdef"[digest[i] >> 4];
        result += "0123456789abcdef"[digest[i] & 15];
    }
    return result;
}

bool ExtensionCatalog::MayOverrideStartup() const
{
    std::vector<InstalledExtension> entries;
    std::string error;
    if (!Load(entries, error)) return false;
    return std::any_of(entries.begin(), entries.end(), [&](const auto& entry) {
        if (!entry.enabled) return false;
        if (entry.declaresStartupPage.has_value()) return *entry.declaresStartupPage;
        // Installations saved before the hint was introduced.
        return declaresStartupPage(PackagePath(entry)).value_or(true);
    });
}

void ExtensionCatalog::CheckNewIdentity(const std::vector<InstalledExtension>& entries, const std::string& identifier)
{
    if (!identifierValid(identifier)) throw std::runtime_error("Invalid extension identity for this device.");
    auto key = storageKey(identifier);
    if (std::any_of(entries.begin(), entries.end(), [&](const auto& old) { return storageKey(old.identifier) == key; }))
        throw std::runtime_error("This extension identity is already installed. Select it and choose Update.");
}
bool ExtensionCatalog::Install(StagedExtensionPackage& staged, InstalledExtension entry, std::string& error) const
{
    error.clear();
    try {
        if (staged.fInstalled || staged.fDirectory.parent_path() != fRoot / "packages")
            throw std::runtime_error("Prepared import belongs to another catalog or is already installed");
        auto type = fs::symlink_status(staged.Path()).type();
        if (fs::symlink_status(staged.fDirectory).type() != fs::file_type::directory
            || (type != fs::file_type::regular && type != fs::file_type::directory))
            throw std::runtime_error("Prepared import no longer exists");
        entry.package = staged.fDirectory.filename().string();
        entry.declaresStartupPage = declaresStartupPage(staged.Path());
        entry.ReadPrivateBrowsingMode(staged.Path());
        validate(entry);
        std::vector<InstalledExtension> entries;
        if (!Load(entries, error)) return false;
        CheckNewIdentity(entries, entry.identifier);
        const auto nextOrder = NextInstallationOrder(entries);
        if (entry.installationOrder && entry.installationOrder != nextOrder)
            throw std::runtime_error("Extension installation order changed during approval");
        entry.installationOrder = nextOrder;
        entries.push_back(std::move(entry));
        if (!Save(entries, error)) return false;
#ifdef _WIN32
        staged.fArchive.reset();
#endif
        staged.fInstalled = true;
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

bool ExtensionCatalog::SetEnabled(const std::string& identifier, bool enabled, std::string& error) const
{
    std::vector<InstalledExtension> entries;
    if (!Load(entries, error)) return false;
    auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identifier == identifier; });
    if (found == entries.end()) { error = "Extension is not installed"; return false; }
    found->enabled = enabled;
    return Save(entries, error);
}
bool ExtensionCatalog::SetAllowPrivateBrowsing(const std::string& identifier, bool allowed, std::string& error) const
{
    std::vector<InstalledExtension> entries;
    if (!Load(entries, error)) return false;
    auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identifier == identifier; });
    if (found == entries.end()) { error = "Extension is not installed"; return false; }
    if (allowed && found->restrictPrivateBrowsing.value_or(false)) {
        error = "This extension cannot share its normal background with private windows";
        return false;
    }
    found->allowPrivateBrowsing = allowed;
    return Save(entries, error);
}
bool ExtensionCatalog::Forget(const std::string& identifier, std::string& error) const
{
    std::vector<InstalledExtension> entries;
    if (!Load(entries, error)) return false;
    auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identifier == identifier; });
    if (found == entries.end()) { error = "Extension is not installed"; return false; }
    entries.erase(found);
    return Save(entries, error);
}
bool ExtensionCatalog::Modify(const std::string& identifier, const std::function<void(InstalledExtension&)>& change,
    std::string& error) const
{
    std::vector<InstalledExtension> entries;
    if (!Load(entries, error)) return false;
    auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identifier == identifier; });
    if (found == entries.end()) { error = "Extension is not installed"; return false; }
    auto changed = *found;
    change(changed);
    if (changed.identifier != found->identifier || changed.package != found->package
        || changed.installationOrder != found->installationOrder) {
        error = "An installation's identity cannot change";
        return false;
    }
    *found = std::move(changed);
    return Save(entries, error);
}
bool ExtensionCatalog::Replace(StagedExtensionPackage& staged, const InstalledExtension& entry, std::string& error) const
{
    error.clear();
    try {
        if (staged.fInstalled || staged.fDirectory.parent_path() != fRoot / "packages")
            throw std::runtime_error("Prepared update belongs to another catalog or is already installed");
        std::vector<InstalledExtension> entries;
        if (!Load(entries, error)) return false;
        auto found = std::find_if(entries.begin(), entries.end(), [&](const auto& old) { return old.identifier == entry.identifier; });
        if (found == entries.end()) throw std::runtime_error("Extension is not installed");
        auto replacement = entry;
        replacement.package = staged.fDirectory.filename().string();
        replacement.declaresStartupPage = declaresStartupPage(staged.Path());
        replacement.ReadPrivateBrowsingMode(staged.Path());
        replacement.installationOrder = found->installationOrder;
        if (replacement.package == found->package) throw std::runtime_error("The update is the installed package");
        *found = std::move(replacement);
        if (!Save(entries, error)) return false;
#ifdef _WIN32
        staged.fArchive.reset();
#endif
        staged.fInstalled = true;
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}
bool ExtensionCatalog::RemovePackage(const std::string& package, std::string& error) const
{
    error.clear();
    if (!packageValid(package)) { error = "Invalid extension package"; return false; }
    std::vector<InstalledExtension> entries;
    if (!Load(entries, error)) return false;
    if (std::any_of(entries.begin(), entries.end(), [&](const auto& entry) { return storageKey(entry.package) == storageKey(package); })) {
        error = "The package is still installed";
        return false;
    }
    std::error_code failure;
    fs::remove_all(fRoot / "packages" / package, failure);
    if (failure) { error = failure.message(); return false; }
    return true;
}
fs::path ExtensionCatalog::PackagePath(const InstalledExtension& entry) const
{
    return packageValid(entry.package) ? fRoot / "packages" / entry.package / "package" : fs::path();
}
}
