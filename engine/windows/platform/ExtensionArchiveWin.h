/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

#pragma once

#include <algorithm>
#include <array>
#include <pal/crypto/CryptoDigest.h>
#include <string>
#include <unordered_set>
#include <vector>
#include <wtf/FileHandle.h>
#include <wtf/FileSystem.h>
#include <wtf/UUID.h>

namespace WebKit {

// No write or delete sharing. The fingerprint, CRX proofs and ZIP reader
// all see the same bounded bytes, even if the user replaces the original.
static std::expected<std::vector<uint8_t>, WebExtensionArchiveErrorHaiku> readExtensionArchiveWin(const String& path, uint64_t limit, String* fingerprint)
{
    using Error = WebExtensionArchiveErrorHaiku;
    HANDLE raw = ::CreateFileW(path.wideCharacters().span().data(), GENERIC_READ, FILE_SHARE_READ,
        nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    auto input = FileSystem::FileHandle::adopt(raw);
    BY_HANDLE_FILE_INFORMATION info { };
    if (!input || ::GetFileType(raw) != FILE_TYPE_DISK || !::GetFileInformationByHandle(raw, &info)
        || info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return std::unexpected(Error::InvalidArchive);
    auto size = input.size();
    if (!size || *size < 4)
        return std::unexpected(Error::InvalidArchive);
    if (*size > limit || *size > MAXDWORD)
        return std::unexpected(Error::ExpansionLimit);
    std::vector<uint8_t> bytes(*size);
    if (input.read(bytes) != *size)
        return std::unexpected(Error::InvalidArchive);
    if (fingerprint) {
        auto digest = PAL::Crypto::CryptoDigest::create(PAL::Crypto::CryptoDigest::Algorithm::SHA_256);
        digest->addBytes(bytes);
        *fingerprint = digest->toHexString();
    }
    return bytes;
}

// Do not allow directory components that Win32 can reinterpret as devices,
// streams, separators, wildcards or alternate spellings of another entry.
static bool isWindowsExtensionComponent(const std::string& component)
{
    if (component.back() == ' ' || component.back() == '.' || component.find_first_of(R"(<>:"/\|?*)") != std::string::npos
        || std::ranges::any_of(component, [](unsigned char value) { return value < 32; }))
        return false;
    auto stem = component.substr(0, component.find('.'));
    while (!stem.empty() && stem.back() == ' ')
        stem.pop_back();
    for (auto& c : stem) {
        if (c >= 'a' && c <= 'z')
            c -= 'a' - 'A';
    }
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$")
        return false;
    if (stem.starts_with("COM") || stem.starts_with("LPT")) {
        auto suffix = stem.substr(3);
        if ((suffix.size() == 1 && suffix[0] >= '0' && suffix[0] <= '9')
            || suffix == "¹" || suffix == "²" || suffix == "³")
            return false;
    }
    return true;
}

// Only exact, previously created path components can be reused. A collision
// with a case variant, a short file name or an existing object fails closed.
class ExtensionExtractionWin {
public:
    bool ensureDirectory(const String& path, const std::string& key)
    {
        if (m_created.insert(key).second && !::CreateDirectoryW(path.wideCharacters().span().data(), nullptr))
            return false;
        auto attributes = ::GetFileAttributesW(path.wideCharacters().span().data());
        return (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) == FILE_ATTRIBUTE_DIRECTORY;
    }

    size_t count() const { return m_created.size(); }

private:
    std::unordered_set<std::string> m_created;
};

} // namespace WebKit
