#include "FaviconCache.h"
#include "core/Favicon.h"
#include <Bitmap.h>
#include <DataIO.h>
#include <BitmapStream.h>
#include <File.h>
#include <TranslationUtils.h>
#include <TranslatorRoster.h>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <unistd.h>

namespace summit {
static Image ToImage(const BBitmap& source)
{
    Image image;
    BBitmap converted(source.Bounds(), B_RGBA32);
    if (converted.InitCheck() != B_OK || converted.ImportBits(&source) != B_OK) return image;
    const color_space space = source.ColorSpace();
    const bool alpha = space == B_RGBA32 || space == B_RGBA32_BIG || space == B_RGBA15 || space == B_RGBA15_BIG
        || space == B_CMAP8;
    image.width = converted.Bounds().IntegerWidth() + 1;
    image.height = converted.Bounds().IntegerHeight() + 1;
    image.rgba.resize(size_t(image.width) * image.height * 4);
    for (int y = 0; y < image.height; ++y) {
        const auto* row = static_cast<const uint8*>(converted.Bits()) + size_t(y) * converted.BytesPerRow();
        for (int x = 0; x < image.width; ++x) {
            uint8_t* pixel = &image.rgba[(size_t(y) * image.width + x) * 4];
            pixel[0] = row[x * 4 + 2];
            pixel[1] = row[x * 4 + 1];
            pixel[2] = row[x * 4];
            pixel[3] = alpha ? row[x * 4 + 3] : 255;
        }
    }
    return image;
}

static std::unique_ptr<BBitmap> ToBitmap(const Image& image)
{
    if (image.Empty()) return nullptr;
    auto bitmap = std::make_unique<BBitmap>(BRect(0, 0, image.width - 1, image.height - 1), B_RGBA32);
    if (bitmap->InitCheck() != B_OK) return nullptr;
    for (int y = 0; y < image.height; ++y) {
        auto* row = static_cast<uint8*>(bitmap->Bits()) + size_t(y) * bitmap->BytesPerRow();
        for (int x = 0; x < image.width; ++x) {
            const uint8_t* pixel = &image.rgba[(size_t(y) * image.width + x) * 4];
            row[x * 4] = pixel[2];
            row[x * 4 + 1] = pixel[1];
            row[x * 4 + 2] = pixel[0];
            row[x * 4 + 3] = pixel[3];
        }
    }
    return bitmap;
}

// The formats favicons come in, by their first bytes.
static const char* SniffImageMime(std::string_view bytes)
{
    if (bytes.starts_with("\x89PNG\r\n\x1a\n")) return "image/png";
    if (bytes.starts_with("GIF87a") || bytes.starts_with("GIF89a")) return "image/gif";
    if (bytes.starts_with("\xff\xd8\xff")) return "image/jpeg";
    if (bytes.size() >= 12 && bytes.starts_with("RIFF") && bytes.substr(8, 4) == "WEBP") return "image/webp";
    if (bytes.starts_with("BM")) return "image/bmp";
    return nullptr;
}

// The translator that reads a MIME type, with its input format.
static bool FindTranslator(BTranslatorRoster& roster, const char* mime, translator_info& info)
{
    static std::mutex lock;
    static std::map<std::string, translator_info> found;
    std::lock_guard guard(lock);
    if (auto it = found.find(mime); it != found.end()) {
        info = it->second;
        return info.translator != 0;
    }
    translator_info result {};
    translator_id* translators = nullptr;
    int32 count = 0;
    if (roster.GetAllTranslators(&translators, &count) == B_OK) {
        for (int32 i = 0; i < count && !result.translator; ++i) {
            const translation_format* formats = nullptr;
            int32 formatCount = 0;
            if (roster.GetInputFormats(translators[i], &formats, &formatCount) != B_OK) continue;
            for (int32 j = 0; j < formatCount; ++j) {
                if (formats[j].group != B_TRANSLATOR_BITMAP || std::strcmp(formats[j].MIME, mime)) continue;
                result.type = formats[j].type;
                result.translator = translators[i];
                result.group = formats[j].group;
                result.quality = formats[j].quality;
                result.capability = formats[j].capability;
                std::strncpy(result.name, formats[j].name, sizeof(result.name) - 1);
                std::strncpy(result.MIME, formats[j].MIME, sizeof(result.MIME) - 1);
                break;
            }
        }
        delete[] translators;
    }
    found[mime] = result;
    info = result;
    return result.translator != 0;
}

// Any format the Translation Kit knows. Left to itself the kit asks every
// translator whether it reads the data, and some allocate a lot just to
// answer (the RAW translator 750 KiB each time, which the browser's malloc
// then keeps: #620), so the common formats go to their own translator.
static Image Translate(const void* data, size_t size)
{
    BMemoryIO stream(data, size);
    BTranslatorRoster* roster = BTranslatorRoster::Default();
    translator_info info;
    if (const char* mime = SniffImageMime({static_cast<const char*>(data), size});
        roster && mime && FindTranslator(*roster, mime, info)) {
        BBitmapStream output;
        BBitmap* bitmap = nullptr;
        if (roster->Translate(&stream, &info, nullptr, &output, B_TRANSLATOR_BITMAP) == B_OK
            && output.DetachBitmap(&bitmap) == B_OK && bitmap) {
            std::unique_ptr<BBitmap> owned(bitmap);
            return ToImage(*owned);
        }
    }
    std::unique_ptr<BBitmap> bitmap(BTranslationUtils::GetBitmap(&stream));
    return bitmap ? ToImage(*bitmap) : Image();
}

static Image Decode(const void* data, size_t size)
{
    const std::string_view bytes(static_cast<const char*>(data), size);
    if (IsSvg(bytes)) {
        Image image;
        RasterizeSvg(bytes, 32, image);
        return image;
    }
    if (IsIco(bytes)) {
        // Choose the entry ourselves: the translator takes whichever comes first.
        const auto entry = SelectIcoEntry(bytes, 32);
        Image image;
        if (entry.kind == IcoEntryKind::DIB && DecodeDIB(entry.bytes, image)) return image;
        if (entry.kind == IcoEntryKind::PNG) {
            image = Translate(entry.bytes.data(), entry.bytes.size());
            if (!image.Empty()) return image;
        }
    }
    return Translate(data, size);
}

std::unique_ptr<BBitmap> FaviconCache::DecodeIcon(const void* data, size_t size, int pixels)
{
    if (!data || !size) return nullptr;
    return ToBitmap(ScaleImage(Decode(data, size), pixels));
}

FaviconCache::FaviconCache(std::filesystem::path directory, bool persistent)
    : fDirectory(std::move(directory)), fPersistent(persistent) { }

size_t FaviconCache::Entry::Bytes() const
{
    return png.capacity() + dataURL.capacity() + (bitmap ? bitmap->BitsLength() : 0);
}

void FaviconCache::Erase(const std::string& key)
{
    auto it = fEntries.find(key);
    if (it == fEntries.end()) return;
    const auto& entry = it->second;
    if (entry.png.empty()) fMissing.erase(entry.position);
    else {
        fBytes -= entry.Bytes();
        fRecent.erase(entry.position);
    }
    fEntries.erase(it);
}

void FaviconCache::Trim(size_t bytes, size_t misses)
{
    while (fMissing.size() > misses) Erase(fMissing.back());
    while (fRecent.size() > kIcons || fBytes > bytes) Erase(fRecent.back());
}

void FaviconCache::TrimForLowMemory()
{
    // Leave room for the current tabs and buttons. The views own the icons
    // they draw, even when those icons no longer fit here.
    Trim(256 * 1024, 0);
}

FaviconCache::Entry* FaviconCache::Remember(const std::string& key, std::string png, std::shared_ptr<const BBitmap> bitmap)
{
    Erase(key);
    auto& order = png.empty() ? fMissing : fRecent;
    order.push_front(key);
    auto& entry = fEntries.emplace(key, Entry{order.begin(), std::move(bitmap), std::move(png), {}}).first->second;
    const bool missing = entry.png.empty();
    if (!missing) fBytes += entry.Bytes();
    Trim(kBytes, kMisses);
    return missing ? nullptr : &entry;
}

static std::string ReadIcon(const std::filesystem::path& path)
{
    // These are the small PNGs written by Store(). Check their size before
    // reading, and let built-in pages use them without a trip through the
    // Translation Kit or the app_server.
    BFile file(path.c_str(), B_READ_ONLY);
    off_t size;
    if (file.InitCheck() != B_OK || file.GetSize(&size) != B_OK || size < 45 || size > 256 * 1024) return {};
    std::string png(static_cast<size_t>(size), '\0');
    if (file.Read(png.data(), png.size()) != size || png.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0
        || png.compare(12, 4, "IHDR") != 0 || png.compare(png.size() - 8, 4, "IEND") != 0) return {};
    return png;
}

FaviconCache::Entry* FaviconCache::Load(const std::string& key, bool decode)
{
    if (key.empty()) return nullptr;
    Entry* entry;
    if (auto it = fEntries.find(key); it != fEntries.end()) {
        entry = &it->second;
        auto& order = entry->png.empty() ? fMissing : fRecent;
        order.splice(order.begin(), order, entry->position);
        if (entry->png.empty()) return nullptr;
    } else {
        entry = Remember(key, ReadIcon(fDirectory / (key + ".png")));
        if (!entry) return nullptr;
    }
    if (decode && !entry->bitmap) {
        auto image = Translate(entry->png.data(), entry->png.size());
        if (image.width > 32 || image.height > 32) image = ScaleImage(image, 32);
        entry->bitmap = ToBitmap(image);
        if (!entry->bitmap) return Remember(key, {});
        fBytes += entry->bitmap->BitsLength();
        Trim(kBytes, kMisses);
    }
    return entry;
}

FaviconCache::Entry* FaviconCache::Find(const std::string& pageURL, bool decode)
{
    const auto key = FaviconKey(pageURL);
    if (key.empty()) return nullptr;
    if (auto* entry = Load(key, decode)) return entry;
    // www.example.com and example.com are nearly always the same site.
    return Load(key.rfind("www.", 0) == 0 ? key.substr(4) : "www." + key, decode);
}

bool FaviconCache::Store(const std::string& pageURL, const void* data, size_t size, bool persist)
{
    const auto key = FaviconKey(pageURL);
    if (key.empty() || !data || !size) return false;
    // Twice the 16 point size shown, for screens drawn at 200%.
    auto scaled = ScaleImage(Decode(data, size), 32);
    auto png = EncodePNG(scaled);
    auto bitmap = ToBitmap(scaled);
    if (png.empty() || !bitmap) return false;
    const auto path = fDirectory / (key + ".png");
    std::error_code error;
    // One that was kept in memory only is written with the next visit.
    if (auto* existing = Load(key); existing && existing->png == png
        && (!fPersistent || !persist || std::filesystem::exists(path, error))) return false;
    ++fChanges;
    if (!fPersistent || !persist) {
        Remember(key, std::move(png), std::move(bitmap));
        return true;
    }
    error.clear();
    std::filesystem::create_directories(fDirectory, error);
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(png.data(), png.size());
        if (!file.flush()) error = std::make_error_code(std::errc::io_error);
    }
    if (error || std::rename(temporary.c_str(), path.c_str()) != 0) unlink(temporary.c_str());
    Remember(key, std::move(png), std::move(bitmap));
    return true;
}

std::shared_ptr<const BBitmap> FaviconCache::Icon(const std::string& pageURL)
{
    auto* entry = Find(pageURL, true);
    return entry ? entry->bitmap : nullptr;
}

std::string FaviconCache::DataURL(const std::string& pageURL)
{
    auto* entry = Find(pageURL, false);
    if (!entry) return {};
    if (entry->dataURL.empty()) {
        const auto previous = entry->Bytes();
        constexpr std::string_view prefix = "data:image/png;base64,";
        entry->dataURL.reserve(prefix.size() + (entry->png.size() + 2) / 3 * 4);
        entry->dataURL = prefix;
        entry->dataURL += Base64(entry->png);
        fBytes += entry->Bytes() - previous;
        Trim(kBytes, kMisses);
    }
    return entry->dataURL;
}

void FaviconCache::Forget(const std::string& pageURL)
{
    const auto key = FaviconKey(pageURL);
    if (key.empty()) return;
    ++fChanges;
    Erase(key);
    Erase(key.rfind("www.", 0) == 0 ? key.substr(4) : "www." + key);
}
}
