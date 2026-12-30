#include "ExtensionPackage.h"
#include "Protocol.h"
#include "WebAppManifest.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <memory>
#include <fcntl.h>
#include <fstream>
#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif
#include <limits>
#include <stdexcept>
#include <vector>

namespace summit {
namespace fs = std::filesystem;
namespace {
// Raw DEFLATE (RFC 1951), after Mark Adler's puff: small and slow, which
// suits the few kilobytes of an icon or a manifest.
class Inflater {
public:
    Inflater(const unsigned char* input, size_t size, size_t limit) : fInput(input), fSize(size), fLimit(limit) { }
    std::string Run()
    {
        bool last = false;
        do {
            last = Bits(1);
            switch (Bits(2)) {
            case 0: Stored(); break;
            case 1: Fixed(); break;
            case 2: Dynamic(); break;
            default: throw std::runtime_error("invalid block type");
            }
        } while (!last);
        return std::move(fOutput);
    }

private:
    static constexpr int kMaximumBits = 15;
    struct Huffman {
        std::array<short, kMaximumBits + 1> count {};
        std::array<short, 288> symbol {};
    };
    int Bits(int need)
    {
        uint32_t value = fBitBuffer;
        while (fBitCount < need) {
            if (fPosition == fSize) throw std::runtime_error("truncated data");
            value |= uint32_t(fInput[fPosition++]) << fBitCount;
            fBitCount += 8;
        }
        fBitBuffer = value >> need;
        fBitCount -= need;
        return int(value & ((1u << need) - 1));
    }
    void Put(unsigned char byte)
    {
        if (fOutput.size() >= fLimit) throw std::runtime_error("too large");
        fOutput.push_back(char(byte));
    }
    void Stored()
    {
        fBitBuffer = 0;
        fBitCount = 0;
        if (fSize - fPosition < 4) throw std::runtime_error("truncated data");
        const unsigned length = fInput[fPosition] | (fInput[fPosition + 1] << 8);
        const unsigned complement = fInput[fPosition + 2] | (fInput[fPosition + 3] << 8);
        fPosition += 4;
        if (length != (~complement & 0xffff) || fSize - fPosition < length) throw std::runtime_error("invalid stored block");
        for (unsigned i = 0; i < length; ++i) Put(fInput[fPosition++]);
    }
    // 0 for a complete code, > 0 incomplete, < 0 over-subscribed.
    static int Construct(Huffman& huffman, const short* lengths, int count)
    {
        huffman.count.fill(0);
        for (int symbol = 0; symbol < count; ++symbol) ++huffman.count[lengths[symbol]];
        if (huffman.count[0] == count) return 0;
        int left = 1;
        for (int length = 1; length <= kMaximumBits; ++length) {
            left <<= 1;
            left -= huffman.count[length];
            if (left < 0) return left;
        }
        std::array<short, kMaximumBits + 1> offsets {};
        for (int length = 1; length < kMaximumBits; ++length) offsets[length + 1] = offsets[length] + huffman.count[length];
        for (int symbol = 0; symbol < count; ++symbol)
            if (lengths[symbol]) huffman.symbol[offsets[lengths[symbol]]++] = short(symbol);
        return left;
    }
    int Decode(const Huffman& huffman)
    {
        int code = 0, first = 0, index = 0;
        for (int length = 1; length <= kMaximumBits; ++length) {
            code |= Bits(1);
            const int count = huffman.count[length];
            if (code - count < first) return huffman.symbol[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        throw std::runtime_error("invalid code");
    }
    void Codes(const Huffman& lengthCode, const Huffman& distanceCode)
    {
        static constexpr short lengthBase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
            35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
        static constexpr short lengthExtra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
            3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
        static constexpr int distanceBase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
            257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
        static constexpr short distanceExtra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
            7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
        for (;;) {
            int symbol = Decode(lengthCode);
            if (symbol < 256) { Put(static_cast<unsigned char>(symbol)); continue; }
            if (symbol == 256) return;
            symbol -= 257;
            if (symbol >= 29) throw std::runtime_error("invalid length");
            const size_t length = lengthBase[symbol] + Bits(lengthExtra[symbol]);
            symbol = Decode(distanceCode);
            if (symbol >= 30) throw std::runtime_error("invalid distance");
            const size_t distance = distanceBase[symbol] + Bits(distanceExtra[symbol]);
            if (distance > fOutput.size()) throw std::runtime_error("distance too far back");
            for (size_t i = 0; i < length; ++i) Put(static_cast<unsigned char>(fOutput[fOutput.size() - distance]));
        }
    }
    void Fixed()
    {
        static const auto codes = [] {
            std::array<short, 288> lengths {};
            int symbol = 0;
            for (; symbol < 144; ++symbol) lengths[symbol] = 8;
            for (; symbol < 256; ++symbol) lengths[symbol] = 9;
            for (; symbol < 280; ++symbol) lengths[symbol] = 7;
            for (; symbol < 288; ++symbol) lengths[symbol] = 8;
            std::pair<Huffman, Huffman> result;
            Construct(result.first, lengths.data(), 288);
            for (symbol = 0; symbol < 30; ++symbol) lengths[symbol] = 5;
            Construct(result.second, lengths.data(), 30);
            return result;
        }();
        Codes(codes.first, codes.second);
    }
    void Dynamic()
    {
        static constexpr short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
        const int lengthCount = Bits(5) + 257, distanceCount = Bits(5) + 1, codeCount = Bits(4) + 4;
        if (lengthCount > 286 || distanceCount > 30) throw std::runtime_error("bad counts");
        std::array<short, 320> lengths {};
        for (int index = 0; index < codeCount; ++index) lengths[order[index]] = short(Bits(3));
        Huffman lengthCode, distanceCode;
        if (Construct(lengthCode, lengths.data(), 19) != 0) throw std::runtime_error("incomplete code lengths");
        for (int index = 0; index < lengthCount + distanceCount;) {
            int symbol = Decode(lengthCode);
            if (symbol < 16) { lengths[index++] = short(symbol); continue; }
            short length = 0;
            if (symbol == 16) {
                if (!index) throw std::runtime_error("repeat with no first length");
                length = lengths[index - 1];
                symbol = 3 + Bits(2);
            } else if (symbol == 17) symbol = 3 + Bits(3);
            else symbol = 11 + Bits(7);
            if (index + symbol > lengthCount + distanceCount) throw std::runtime_error("too many lengths");
            while (symbol--) lengths[index++] = length;
        }
        if (!lengths[256]) throw std::runtime_error("no end-of-block code");
        int error = Construct(lengthCode, lengths.data(), lengthCount);
        if (error && (error < 0 || lengthCount != lengthCode.count[0] + lengthCode.count[1]))
            throw std::runtime_error("incomplete literal/length code");
        error = Construct(distanceCode, lengths.data() + lengthCount, distanceCount);
        if (error && (error < 0 || distanceCount != distanceCode.count[0] + distanceCode.count[1]))
            throw std::runtime_error("incomplete distance code");
        Codes(lengthCode, distanceCode);
    }

    const unsigned char* fInput;
    size_t fSize, fPosition = 0, fLimit;
    uint32_t fBitBuffer = 0;
    int fBitCount = 0;
    std::string fOutput;
};

uint32_t CRC32(const std::string& data)
{
    static const auto table = [] {
        std::array<uint32_t, 256> result {};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t value = i;
            for (int bit = 0; bit < 8; ++bit) value = value & 1 ? 0xedb88320u ^ (value >> 1) : value >> 1;
            result[i] = value;
        }
        return result;
    }();
    uint32_t crc = 0xffffffffu;
    for (unsigned char byte : data) crc = table[(crc ^ byte) & 0xff] ^ (crc >> 8);
    return crc ^ 0xffffffffu;
}

uint32_t Little16(const unsigned char* bytes) { return bytes[0] | (bytes[1] << 8); }
uint32_t Little32(const unsigned char* bytes)
{
    return bytes[0] | (bytes[1] << 8) | (bytes[2] << 16) | (uint32_t(bytes[3]) << 24);
}

// A ZIP archive's central directory, which may follow a CRX3 header: offsets
// in it are then counted from the archive's own start (base).
struct ArchiveMember {
    std::string name;
    uint32_t method = 0, crc = 0, compressedSize = 0, size = 0, localOffset = 0;
    // Unix mode in the upper half when made on Unix (versionMadeBy >> 8 == 3).
    uint32_t versionMadeBy = 0, externalAttributes = 0;
};
struct Archive {
    std::ifstream file;
    std::string_view memory;
    uint64_t fileSize = 0, base = 0;
    std::vector<ArchiveMember> members;
    bool ReadAt(uint64_t offset, size_t size, std::vector<unsigned char>& bytes)
    {
        if (offset > fileSize || size > fileSize - offset) return false;
        if (!memory.empty()) {
            const auto part = memory.substr(offset, size);
            bytes.assign(part.begin(), part.end());
            return true;
        }
        bytes.resize(size);
        file.clear();
        file.seekg(std::streamoff(offset));
        return file && file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size)) && size_t(file.gcount()) == size;
    }
};

bool ReadDirectory(Archive& archive)
{
    const uint64_t fileSize = archive.fileSize;
    if (fileSize < 22) return false;
    // The end of central directory record, with a comment of up to 64 KiB.
    const size_t tailSize = size_t(std::min<uint64_t>(fileSize, 22 + 65535));
    std::vector<unsigned char> tail;
    if (!archive.ReadAt(fileSize - tailSize, tailSize, tail)) return false;
    size_t end = std::string::npos;
    for (size_t i = tailSize - 22 + 1; i-- > 0;)
        if (Little32(&tail[i]) == 0x06054b50) { end = i; break; }
    if (end == std::string::npos) return false;
    const uint64_t endOffset = fileSize - tailSize + end;
    const uint32_t directorySize = Little32(&tail[end + 12]), directoryOffset = Little32(&tail[end + 16]);
    if (directoryOffset == 0xffffffffu || directorySize > endOffset || directoryOffset > endOffset - directorySize)
        return false;
    archive.base = endOffset - directorySize - directoryOffset;
    std::vector<unsigned char> directory;
    if (directorySize > 64 * 1024 * 1024 || !archive.ReadAt(endOffset - directorySize, directorySize, directory))
        return false;
    for (size_t at = 0; at + 46 <= directory.size();) {
        if (Little32(&directory[at]) != 0x02014b50) return false;
        ArchiveMember member;
        member.versionMadeBy = Little16(&directory[at + 4]);
        member.method = Little16(&directory[at + 10]);
        member.crc = Little32(&directory[at + 16]);
        member.compressedSize = Little32(&directory[at + 20]);
        member.size = Little32(&directory[at + 24]);
        const uint32_t nameLength = Little16(&directory[at + 28]);
        const uint32_t extraLength = Little16(&directory[at + 30]), commentLength = Little16(&directory[at + 32]);
        member.externalAttributes = Little32(&directory[at + 38]);
        member.localOffset = Little32(&directory[at + 42]);
        if (at + 46 + nameLength > directory.size()) return false;
        member.name.assign(reinterpret_cast<const char*>(&directory[at + 46]), nameLength);
        at += 46 + nameLength + extraLength + commentLength;
        archive.members.push_back(std::move(member));
    }
    return true;
}

bool OpenArchive(const fs::path& path, Archive& archive)
{
    auto& file = archive.file;
    file.open(path, std::ios::binary | std::ios::ate);
    if (!file) return false;
    archive.fileSize = uint64_t(file.tellg());
    return ReadDirectory(archive);
}

std::optional<std::string> ReadMember(Archive& archive, const ArchiveMember& member, size_t limit)
{
    if (member.size > limit || (member.method != 0 && member.method != 8) || member.compressedSize == 0xffffffffu)
        return std::nullopt;
    std::vector<unsigned char> local;
    if (!archive.ReadAt(archive.base + member.localOffset, 30, local) || Little32(local.data()) != 0x04034b50)
        return std::nullopt;
    const uint64_t dataOffset = archive.base + member.localOffset + 30 + Little16(&local[26]) + Little16(&local[28]);
    std::vector<unsigned char> data;
    if (member.compressedSize > 128 * 1024 * 1024 || dataOffset + member.compressedSize > archive.fileSize
        || !archive.ReadAt(dataOffset, member.compressedSize, data))
        return std::nullopt;
    std::string contents;
    try {
        contents = member.method == 0 ? std::string(data.begin(), data.end())
            : Inflater(data.data(), data.size(), limit).Run();
    } catch (const std::exception&) {
        return std::nullopt;
    }
    if (contents.size() != member.size || CRC32(contents) != member.crc) return std::nullopt;
    return contents;
}

std::optional<std::string> ReadArchiveMember(const fs::path& path, const std::string& name, size_t limit)
{
    Archive archive;
    if (!OpenArchive(path, archive)) return std::nullopt;
    for (const auto& member : archive.members)
        if (member.name == name) return ReadMember(archive, member, limit);
    return std::nullopt;
}

std::vector<std::string> SplitPath(const std::string& path)
{
    std::vector<std::string> parts;
    size_t begin = 0;
    for (;;) {
        const auto slash = path.find('/', begin);
        parts.push_back(path.substr(begin, slash == std::string::npos ? std::string::npos : slash - begin));
        if (slash == std::string::npos) return parts;
        begin = slash + 1;
    }
}

bool EndsWith(const std::string& text, const std::string& suffix)
{
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

int IconSize(const std::string& key)
{
    if (key.empty() || key.size() > 5 || !std::all_of(key.begin(), key.end(), [](char c) { return c >= '0' && c <= '9'; }))
        return 0;
    return std::stoi(key);
}

// From a manifest's {"16": "a.png", "48": "b.png"} (or one path for any
// size), the paths in the order to try them for size pixels.
void AddIconCandidates(const nlohmann::json& icons, int size, std::vector<std::string>& paths)
{
    auto raster = [](const std::string& path) {
        std::string lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return lower.size() < 4 || lower.compare(lower.size() - 4, 4, ".svg") != 0;
    };
    if (icons.is_string()) {
        if (raster(icons.get<std::string>())) paths.push_back(icons.get<std::string>());
        return;
    }
    if (!icons.is_object()) return;
    std::vector<std::pair<int, std::string>> sized;
    for (const auto& [key, value] : icons.items())
        if (const int pixels = IconSize(key); pixels > 0 && value.is_string() && raster(value.get<std::string>()))
            sized.emplace_back(pixels, value.get<std::string>());
    // At least size, smallest first; then the smaller ones, largest first.
    std::sort(sized.begin(), sized.end(), [size](const auto& a, const auto& b) {
        const bool aLarge = a.first >= size, bLarge = b.first >= size;
        if (aLarge != bLarge) return aLarge;
        return aLarge ? a.first < b.first : a.first > b.first;
    });
    for (const auto& item : sized) paths.push_back(item.second);
}
}

// Package staging preserves internal directory links. Resolve their destination
// inside the installed package, then open each component relative to its parent.
#ifndef _WIN32
static std::optional<std::string> ReadDirectoryMember(const fs::path& package, const std::string& name, size_t limit)
{
    std::error_code error;
    const auto root = fs::canonical(package, error);
    if (error) return std::nullopt;
    const auto path = root / name;
    if (!fs::is_regular_file(fs::symlink_status(path, error))) return std::nullopt;
    const auto physical = fs::canonical(path, error);
    if (error) return std::nullopt;
    const auto member = physical.lexically_relative(root);
    if (member.empty() || *member.begin() == "..") return std::nullopt;

    int directory = ::open(root.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (directory < 0) return std::nullopt;
    for (const auto& part : member.parent_path()) {
        int child = ::openat(directory, part.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        ::close(directory);
        if (child < 0) return std::nullopt;
        directory = child;
    }
    int file = ::openat(directory, member.filename().c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    ::close(directory);
    if (file < 0) return std::nullopt;
    FILE* stream = ::fdopen(file, "rb");
    if (!stream) {
        ::close(file);
        return std::nullopt;
    }
    std::unique_ptr<FILE, int (*)(FILE*)> input(stream, ::fclose);
    struct stat info;
    if (::fstat(file, &info) || !S_ISREG(info.st_mode) || info.st_size < 0 || uint64_t(info.st_size) > limit)
        return std::nullopt;
    std::string contents(static_cast<size_t>(info.st_size), '\0');
    if (::fread(contents.data(), 1, contents.size(), stream) != contents.size()) return std::nullopt;
    return contents;
}

#endif

std::optional<std::string> ReadZipMember(std::string_view bytes, std::string_view name, size_t limit)
{
    Archive archive;
    archive.memory = bytes;
    archive.fileSize = bytes.size();
    if (!ReadDirectory(archive) || archive.base) return std::nullopt;
    for (const auto& member : archive.members)
        if (member.name == name) return ReadMember(archive, member, limit);
    return std::nullopt;
}

std::optional<std::string> ReadExtensionPackageFile(const fs::path& package, std::string name, size_t limit)
{
    while (!name.empty() && name.front() == '/') name.erase(0, 1);
    if (name.compare(0, 2, "./") == 0) name.erase(0, 2);
    if (name.empty() || name.find('\0') != std::string::npos) return std::nullopt;
    for (size_t start = 0; start <= name.size();) {
        const auto next = name.find('/', start);
        const auto part = name.substr(start, next == std::string::npos ? next : next - start);
        if (part.empty() || part == "." || part == "..") return std::nullopt;
        if (next == std::string::npos) break;
        start = next + 1;
    }
    std::error_code error;
#ifndef _WIN32
    if (fs::is_directory(package, error))
        return ReadDirectoryMember(package, name, limit);
#endif
    if (!fs::is_regular_file(package, error)) return std::nullopt;
    return ReadArchiveMember(package, name, limit);
}

std::string ExtensionThemeFramePath(const nlohmann::json& arguments)
{
    if (!arguments.is_object()) return {};
    auto base = arguments.find("baseURL");
    auto theme = arguments.find("theme");
    if (base == arguments.end() || !base->is_string() || theme == arguments.end() || !theme->is_object()) return {};
    auto images = theme->find("images");
    if (images == theme->end() || !images->is_object()) return {};
    auto frame = images->find("theme_frame");
    if (frame == images->end() || !frame->is_string()) return {};
    const auto& baseURL = base->get_ref<const std::string&>();
    if (!IsExtensionPageURL(baseURL) || baseURL.back() != '/') return {};
    auto url = ResolveURL(baseURL, frame->get_ref<const std::string&>());
    if (url.compare(0, baseURL.size(), baseURL) != 0) return {};
    auto path = url.substr(baseURL.size());
    path.resize(std::min(path.size(), path.find_first_of("?#")));
    std::string name;
    for (size_t i = 0; i < path.size(); ++i) {
        if (path[i] != '%') {
            name += path[i];
            continue;
        }
        if (i + 2 >= path.size()) return {};
        unsigned byte;
        const auto end = path.data() + i + 3;
        auto result = std::from_chars(end - 2, end, byte, 16);
        if (result.ec != std::errc() || result.ptr != end) return {};
        name += static_cast<char>(byte);
        i += 2;
    }
    return name;
}

std::optional<fs::path> SafariWebExtensionResources(const fs::path& bundle)
{
    std::error_code error;
    if (!fs::is_directory(bundle, error)) return std::nullopt;
    const auto resources = [&](const fs::path& appex) -> std::optional<fs::path> {
        const auto folder = appex / "Contents" / "Resources";
        if (fs::is_regular_file(folder / "manifest.json", error)) return folder;
        return std::nullopt;
    };
    if (bundle.extension() == ".appex") return resources(bundle);
    const auto plugIns = bundle / "Contents" / "PlugIns";
    if (!fs::is_directory(plugIns, error)) return std::nullopt;
    // In name order, so that the same app gives the same extension.
    std::vector<fs::path> extensions;
    for (const auto& entry : fs::directory_iterator(plugIns, error))
        if (entry.path().extension() == ".appex" && entry.is_directory(error)) extensions.push_back(entry.path());
    std::sort(extensions.begin(), extensions.end());
    for (const auto& appex : extensions)
        if (auto found = resources(appex)) return found;
    return std::nullopt;
}

std::optional<std::string> SafariWebExtensionArchiveFolder(const fs::path& path)
{
    Archive archive;
    if (!OpenArchive(path, archive)) return std::nullopt;
    std::vector<std::string> folders;
    for (const auto& member : archive.members) {
        // An extension of its own, and macOS's resource forks.
        if (member.name == "manifest.json") return std::nullopt;
        if (member.name.compare(0, 9, "__MACOSX/") == 0 || !EndsWith(member.name, "/manifest.json")) continue;
        const auto parts = SplitPath(member.name);
        // [..., App.app, Contents, PlugIns,] Name.appex, [Contents, Resources,] manifest.json
        size_t appex = parts.size();
        for (size_t i = 0; i + 1 < parts.size(); ++i)
            if (EndsWith(parts[i], ".appex") && parts[i].size() > 6) appex = i;
        if (appex == parts.size()) continue;
        const size_t rest = parts.size() - appex - 1;
        const bool mac = rest == 3 && parts[appex + 1] == "Contents" && parts[appex + 2] == "Resources";
        if (!mac && rest != 1) continue;
        // Inside an app: Contents/PlugIns (macOS) or PlugIns (iOS, flat).
        if (appex >= 2 && parts[appex - 1] == "PlugIns") {
            const size_t app = parts[appex - 2] == "Contents" ? appex - 3 : appex - 2;
            if (app >= parts.size() || !EndsWith(parts[app], ".app")) continue;
        }
        folders.push_back(member.name.substr(0, member.name.size() - std::string("manifest.json").size()));
    }
    if (folders.empty()) return std::nullopt;
    // In name order, as SafariWebExtensionResources() picks.
    std::sort(folders.begin(), folders.end());
    return folders.front();
}

void ExtractArchiveFolder(const fs::path& path, const std::string& folder, const fs::path& destination, uint64_t limit,
    std::optional<uint64_t> expectedBase)
{
    Archive archive;
    if (!OpenArchive(path, archive)) throw std::runtime_error("The archive cannot be read");
    std::error_code error;
    if (expectedBase && archive.base != *expectedBase)
        throw std::runtime_error("Extension archive does not begin at the signed offset");
    if (!fs::create_directory(destination, error) && !error)
        throw std::runtime_error("Extension destination already exists");
    if (error) throw std::runtime_error(error.message());
    uint64_t total = 0;
    unsigned entries = 0;
    for (const auto& member : archive.members) {
        if (member.name.size() <= folder.size() || member.name.compare(0, folder.size(), folder) != 0) continue;
        if (++entries > 10000) throw std::runtime_error("Extension contains too many files");
        const std::string relative = member.name.substr(folder.size());
        const bool directory = relative.back() == '/';
        const auto parts = SplitPath(directory ? relative.substr(0, relative.size() - 1) : relative);
        if (parts.size() > 32) throw std::runtime_error("Extension directory nesting is too deep");
        for (const auto& part : parts)
            if (part.empty() || part == "." || part == ".." || part.find('\0') != std::string::npos || part.find('\\') != std::string::npos)
                throw std::runtime_error("Extension archive has an unsafe path");
        const uint32_t mode = (member.versionMadeBy >> 8) == 3 ? member.externalAttributes >> 16 : 0;
        if ((mode & 0170000) == 0120000) throw std::runtime_error("Extension archive has a symbolic link");
        fs::path target = destination;
        for (const auto& part : parts) target /= part;
        if (directory) {
            fs::create_directories(target, error);
            if (error) throw std::runtime_error(error.message());
            continue;
        }
        fs::create_directories(target.parent_path(), error);
        if (error) throw std::runtime_error(error.message());
        if (member.size > 64 * 1024 * 1024 || member.size > limit - total)
            throw std::runtime_error("Extension import exceeds its size limit");
        auto contents = ReadMember(archive, member, member.size);
        if (!contents) throw std::runtime_error("Extension archive member is damaged: " + relative);
        total += contents->size();
        if (fs::exists(target)) throw std::runtime_error("Duplicate extension archive file");
        std::ofstream output(target, std::ios::binary | std::ios::trunc);
        if (!output.write(contents->data(), std::streamsize(contents->size())) || !output.flush())
            throw std::runtime_error("Extension file cannot be written: " + relative);
    }
    if (!fs::is_regular_file(destination / "manifest.json", error))
        throw std::runtime_error("The Safari extension has no manifest.json");
}

std::string ExtensionDefaultActionArea(const nlohmann::json& manifest)
{
    if (!manifest.is_object()) return {};
    const auto version = manifest.find("manifest_version");
    if (version == manifest.end() || (*version != 2 && *version != 3)) return {};
    const auto action = manifest.find(*version == 3 ? "action" : "browser_action");
    if (action == manifest.end() || !action->is_object()) return {};
    auto area = action->find("default_area");
    if (area != action->end() && (*area == "menupanel" || *area == "personaltoolbar" || *area == "tabstrip"))
        return area->get<std::string>();
    return "navbar";
}

std::string ExtensionStartupURL(const nlohmann::json& manifest)
{
    const auto settings = manifest.find("chrome_settings_overrides");
    if (settings == manifest.end() || !settings->is_object()) return {};
    const auto pages = settings->find("startup_pages");
    if (pages == settings->end() || !pages->is_array()) return {};
    for (const auto& page : *pages) {
        if (!page.is_string()) continue;
        const auto& url = page.get_ref<const std::string&>();
        if (url.size() <= 4096 && !ProtocolOrigin(url).empty()
            && std::none_of(url.begin(), url.end(), [](unsigned char c) { return c <= 32 || c == 127; }))
            return url;
    }
    return {};
}

ExtensionOverrides ParseExtensionOverrides(const std::string& text, const std::string& baseURL, const std::string& identifier)
{
    ExtensionOverrides result;
    std::string source = text;
    if (source.compare(0, 3, "\xEF\xBB\xBF") == 0) source.erase(0, 3);
    const auto manifest = nlohmann::json::parse(source, nullptr, false, true);
    if (!manifest.is_object() || baseURL.empty() || baseURL.back() != '/') return result;
    // An extension path, or (for the homepage) an http(s) address.
    auto resolve = [&](const nlohmann::json& value, bool web) -> std::string {
        if (!value.is_string()) return {};
        auto text = value.get<std::string>();
        if (text.empty() || text.size() > 4096 || text.find_first_of("\r\n") != std::string::npos) return {};
        // Anything with a scheme ("https:", "javascript:") is an address.
        const auto colon = text.find(':');
        if (colon != std::string::npos && colon < text.find_first_of("/?#"))
            return web && (text.starts_with("https://") || text.starts_with("http://")) ? text : std::string();
        while (!text.empty() && text.front() == '/') text.erase(0, 1);
        return baseURL + text;
    };
    if (const auto overrides = manifest.find("chrome_url_overrides"); overrides != manifest.end() && overrides->is_object()) {
        if (overrides->contains("bookmarks")) result.bookmarks = resolve(overrides->at("bookmarks"), false);
        if (overrides->contains("history")) result.history = resolve(overrides->at("history"), false);
    }
    if (const auto settings = manifest.find("chrome_settings_overrides"); settings != manifest.end() && settings->is_object()) {
        if (settings->contains("homepage"))
            result.homepage = resolve(settings->at("homepage"), true);
        if (const auto provider = settings->find("search_provider"); !identifier.empty() && provider != settings->end() && provider->is_object()) {
            auto field = [&](const char* key) -> std::string {
                auto value = provider->find(key);
                return value != provider->end() && value->is_string() ? value->get<std::string>() : std::string();
            };
            auto name = Trim(field("name"));
            auto url = field("search_url");
            auto params = field("search_url_get_params");
            if (!params.empty()) {
                const auto hash = url.find('#');
                const auto beforeHash = url.substr(0, hash);
                url.insert(beforeHash.size(), (beforeHash.find('?') == std::string::npos ? "?" : "&") + params);
            }
            if (!name.empty() && name.size() <= 256 && field("search_url_post_params").empty()
                && url.size() <= 8192 && ProtocolOrigin(url).starts_with("https://")
                && url.find("{searchTerms}") != std::string::npos
                && std::none_of(url.begin(), url.end(), [](unsigned char c) { return c <= 32 || c == 127; })) {
                const auto requested = provider->find("is_default");
                result.searchProvider = SearchEngine { "extension:" + identifier, DisplayText(name, 128), std::move(url),
                    Trim(field("keyword")), requested != provider->end() && requested->is_boolean() && requested->get<bool>() };
            }
        }
    }
    if (const auto handlers = manifest.find("protocol_handlers"); handlers != manifest.end() && handlers->is_array()) {
        for (const auto& handler : *handlers) {
            if (!handler.is_object() || !handler.contains("protocol") || !handler["protocol"].is_string()) continue;
            auto scheme = handler["protocol"].get<std::string>();
            std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](unsigned char c) { return std::tolower(c); });
            auto url = handler.contains("uriTemplate") ? resolve(handler["uriTemplate"], true) : std::string();
            if (url.find("%s") == std::string::npos || !IsWebHandlerScheme(scheme)) continue;
            const auto name = handler.contains("name") && handler["name"].is_string() ? handler["name"].get<std::string>() : std::string();
            result.protocolHandlers.push_back({scheme, name, url});
        }
    }
    return result;
}

std::optional<SearchEngine> ReadExtensionSearchProvider(const fs::path& package, const std::string& baseURL, const std::string& identifier)
{
    auto manifest = ReadExtensionPackageFile(package, "manifest.json", 1024 * 1024);
    return manifest ? ParseExtensionOverrides(*manifest, baseURL, identifier).searchProvider : std::nullopt;
}

std::optional<bool> ExtensionExcludesPrivateBrowsing(const fs::path& package, const std::string& identifier)
{
    const auto text = ReadExtensionPackageFile(package, "manifest.json", 1024 * 1024);
    if (!text) return std::nullopt;
    const auto manifest = nlohmann::json::parse(*text, nullptr, false, true);
    if (!manifest.is_object()) return std::nullopt;
    const auto mode = manifest.find("incognito");
    if (mode == manifest.end() || !mode->is_string()) return false;
    if (*mode != "split") return *mode == "not_allowed";
    if (identifier.size() == 32 && std::all_of(identifier.begin(), identifier.end(), [](char c) { return c >= 'a' && c <= 'p'; }))
        return false;
    if (identifier.find('@') != std::string::npos || (!identifier.empty() && identifier.front() == '{' && identifier.back() == '}'))
        return true;
    for (const auto* key : { "browser_specific_settings", "applications" }) {
        const auto settings = manifest.find(key);
        if (settings != manifest.end() && settings->is_object() && settings->contains("gecko") && settings->at("gecko").is_object())
            return true;
    }
    return false;
}

std::string ExtensionIconData(const fs::path& package, int size)
{
    const auto text = ReadExtensionPackageFile(package, "manifest.json", 1024 * 1024);
    if (!text) return {};
    std::string source = *text;
    if (source.compare(0, 3, "\xEF\xBB\xBF") == 0) source.erase(0, 3);
    const auto manifest = nlohmann::json::parse(source, nullptr, false, true);
    if (!manifest.is_object()) return {};
    std::vector<std::string> paths;
    if (manifest.contains("icons")) AddIconCandidates(manifest["icons"], size, paths);
    for (const char* key : { "action", "browser_action", "page_action" }) {
        const auto action = manifest.find(key);
        if (action != manifest.end() && action->is_object() && action->contains("default_icon"))
            AddIconCandidates(action->at("default_icon"), size, paths);
    }
    for (const auto& path : paths) {
        auto data = ReadExtensionPackageFile(package, path, 2 * 1024 * 1024);
        if (data && !data->empty()) return *data;
    }
    return {};
}
}
