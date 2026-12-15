#pragma once
#include <filesystem>
#include <cstdint>
#include <list>
#include <map>
#include <memory>
#include <string>

class BBitmap;

namespace summit {
// Site icons, 16 points at 2x, keyed by host and kept as PNG files in the
// profile. Each browser window has its own cache, used only from its thread.
class FaviconCache {
public:
    // A cache that does not persist (a private window's) reads icons from the
    // directory but keeps the ones it is given in memory only.
    explicit FaviconCache(std::filesystem::path directory, bool persistent = true);
    FaviconCache(const FaviconCache&) = delete;
    FaviconCache& operator=(const FaviconCache&) = delete;
    // Decodes an icon file (ICO, PNG, GIF, JPEG, WebP…) delivered for a page.
    // Returns true when that site's icon changed. An off-the-record visit's
    // icon (#345) stays in memory only, even in a regular window.
    bool Store(const std::string& pageURL, const void* data, size_t size, bool persist = true);
    // A displayed icon stays alive across eviction and profile changes.
    std::shared_ptr<const BBitmap> Icon(const std::string& pageURL);
    // The site's icon as a data: URL for the built-in pages, or empty.
    std::string DataURL(const std::string& pageURL);
    // Drops the site's cached icon so it is read from disk again (another
    // window stored a new one).
    void Forget(const std::string& pageURL);
    void TrimForLowMemory();
    // Decodes an icon file as Store() does, scaled to pixels x pixels
    // (B_RGBA32), or null. Any thread.
    static std::unique_ptr<BBitmap> DecodeIcon(const void* data, size_t size, int pixels);
    // Counts icons stored or forgotten: what Icon() returns may have changed.
    uint64_t Changes() const { return fChanges; }

private:
    static constexpr size_t kBytes = 4 * 1024 * 1024;
    static constexpr size_t kIcons = 512;
    static constexpr size_t kMisses = 256;
    struct Entry {
        std::list<std::string>::iterator position;
        std::shared_ptr<const BBitmap> bitmap;
        std::string png; // Empty for a disk miss.
        std::string dataURL; // Encoded on first use by a built-in page.
        size_t Bytes() const;
    };
    Entry* Find(const std::string& pageURL, bool decode);
    Entry* Load(const std::string& key, bool decode = false);
    Entry* Remember(const std::string& key, std::string png, std::shared_ptr<const BBitmap> bitmap = {});
    void Erase(const std::string& key);
    void Trim(size_t bytes, size_t misses);
    uint64_t fChanges = 0;
    std::filesystem::path fDirectory;
    bool fPersistent = true;
    size_t fBytes = 0;
    std::list<std::string> fRecent, fMissing;
    std::map<std::string, Entry> fEntries;
};
}
