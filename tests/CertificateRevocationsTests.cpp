
#include "core/CertificateRevocations.h"
#include "TestPosix.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>

using namespace summit::revocations;
using nlohmann::json;

static std::string snapshot(const json& header)
{
    auto text = header.dump();
    std::string bytes { static_cast<char>(text.size()), static_cast<char>(text.size() >> 8) };
    bytes += text;
    bytes.append(32, '\0'); // Issuer SPKI hash.
    bytes.append("\1\0\0\0\1\x80", 6); // One positive serial, without DER sign padding.
    return bytes;
}

static std::string hex(const Hash& bytes)
{
    std::string result;
    for (auto byte : bytes) {
        result += "0123456789abcdef"[byte >> 4];
        result += "0123456789abcdef"[byte & 15];
    }
    return result;
}

int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        if (!ok) { ++failures; std::cerr << label << '\n'; }
    };
    const std::string key = std::string(43, 'A') + '=';
    const json header {
        { "ContentType", "CRLSet" }, { "Version", 0 }, { "Sequence", 19 },
        { "NumParents", 1 }, { "NotAfter", 100000 }, { "BlockedSPKIs", { key } },
        { "BlockedInterceptionSPKIs", { key } }, { "LimitedSubjects", { { key, { key } } } }
    };
    const auto data = snapshot(header);
    auto result = Parse(data, 123);
    if (!result || result->entries.size() != 4) return 1;
    const auto& entries = result->entries;
    check(result->sequence == 19 && result->expires == 100000, "metadata");
    check(hex(entries[0]) == "4bf7f45d53f3160f15b912ab5f22acf5d4228643aa58d6b7d60e05635567e10d", "issuer and serial");
    check(hex(entries[1]) == "6c84772df7a61700203543f992df435b3f0868be6bcbb68a9aa88ff9166893c2", "deduplicated key");
    check(hex(entries[2]) == "761a7dcaa50d14271348642718611bd798ca2f728dea6e24fc91fbc5cc583c4b", "allowed key");
    check(hex(entries[3]) == "85734829eeb6ea632331c707eb75e31fa0e4fda22510c47a2219540b25f0d49c", "limited subject");
    check(!Verify(data, 123), "raw list is not a signed component");
    check(!Parse(data, 100000), "expired");
    for (size_t length = 0; length < data.size(); ++length)
        check(!Parse(std::string_view(data).substr(0, length), 123), "truncated");
    check(!Parse(data + "x", 123), "trailing data");
    for (auto field : { "NumParents", "ContentType", "Sequence", "Version", "NotAfter" }) {
        auto broken = header;
        broken.erase(field);
        check(!Parse(snapshot(broken), 123), field);
    }
    for (const json change : { json{{"Sequence", -1}}, json{{"DeltaFrom", 18}}, json{{"Version", 2}},
             json{{"NumParents", 2}}, json{{"BlockedSPKIs", {"?"}}}, json{{"LimitedSubjects", {{key, nullptr}}}} }) {
        auto broken = header;
        broken.update(change);
        check(!Parse(snapshot(broken), 123), "invalid metadata");
    }
    auto malformed = data;
    malformed[malformed.size() - 2] = 0;
    check(!Parse(malformed, 123), "zero length serial");

    namespace fs = std::filesystem;
    const auto directory = fs::temp_directory_path() / ("summit-revocations-" + std::to_string(getpid()));
    if (!fs::create_directory(directory)) return 1;
    const auto path = directory / kFile;
    std::string error;
    check(NextCheck(directory, 123) == 133, "new profile");
    check(Install(path, *result, error), "first install");
    check(fs::file_size(path) == 88 + 32 * entries.size(), "index layout");
    std::ofstream(directory / "crlset.checked") << 120;
    check(NextCheck(directory, 123) == 120 + 21600, "cached");
    result->sequence--;
    check(!Install(path, *result, error), "rollback");
    result->sequence++;
    result->source[0]++;
    check(!Install(path, *result, error), "conflict");
    result->sequence++;
    check(Install(path, *result, error), "replace");
    fs::resize_file(path, 88);
    result->sequence--;
    check(!Install(path, *result, error), "rollback after data damage");
    result->sequence++;
    check(Install(path, *result, error), "repair");
    check(!fs::exists(path.string() + ".new"), "no leftovers");
    fs::remove_all(directory);
    return failures ? 1 : 0;
}
