#pragma once

#include "ListsManifest.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::revocations {
using Hash = std::array<unsigned char, 32>;

struct Index {
    uint32_t sequence = 0;
    int64_t expires = 0;
    Hash source {};
    std::vector<Hash> entries;
};

// Parse a CRLSet v0 full snapshot. Both the signing job and the browser
// authenticate Chromium's component before passing its data to the parser.
std::optional<Index> Parse(std::string_view data, int64_t now);
std::optional<Index> Verify(std::string_view crx, int64_t now);

// The network process reads only this sorted index. It never opens an archive.
// Install replaces the file atomically and refuses to move backwards.
inline constexpr char kFile[] = "crlset.bin";
bool Install(const std::filesystem::path&, const Index&, std::string& error);

// Run on the background list worker, including when phishing warnings are
// off. Returns the next check time in Unix seconds. No per-site requests.
int64_t NextCheck(const std::filesystem::path& directory, int64_t now);
int64_t Refresh(const std::filesystem::path& directory, ListMirror&, const ListMirror::Fetch&, int64_t now,
    std::string& error);
}
