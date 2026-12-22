#include "core/ListsManifest.h"
#include "core/ReleaseSignature.h"
#include "TestPosix.h"
#include <fstream>
#include <iostream>

int main()
{
    using namespace summit;
    // Signed offline by a discarded test key, unrelated to either production key.
    const std::vector<std::string> keys { "RWTXPeZ0/02iil/Gxv6RFrmn7KjqdhGgAedKTtHUgL24EEJg711C3cJD" };
    const std::string manifest = R"({"issued":1800000000,"lists":[{"name":"easylist","file":"list-easylist-ba7816bf8f01cfea","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","fetched":1800000000,"expires":1800604800,"url":"https://example.org/list"},)"
        R"({"name":"publisher","file":"","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","fetched":1800000000,"expires":1800604800,"url":"https://example.org/list"}]})";
    const std::string signature = R"(untrusted comment: test
RUTXPeZ0/02iim+kKeOsCZpcuTs2iPevu3zUN7YawnmDGelk0hrohrAikIoiI23eNRBhmpg3mrUqAMqejj7xxRgqWMTFmKltYgQ=
trusted comment: summit lists 2027-01-15
t4NSpACoIxJAjPmCwAC6QSrwgiBZMOk3WvevZB+VkWML2HGYCh5vt/LDXs5UkuX+USa2BWLrJtrJYo1K+0DWCA==
)";
    const std::string wrongDate = R"(untrusted comment: test
RUTXPeZ0/02iim+kKeOsCZpcuTs2iPevu3zUN7YawnmDGelk0hrohrAikIoiI23eNRBhmpg3mrUqAMqejj7xxRgqWMTFmKltYgQ=
trusted comment: summit lists 2027-01-16
i0lribGmkhbFcQpJUEyl+XMYkgXlcghjX9yY+mbgvI0JARowQM0OqEzvPMqBjs1kFcHz9sc4TyCXlnEWbIk/AQ==
)";
    int failures = 0;
    auto check = [&](bool ok, const char* label) {
        if (!ok) { ++failures; std::cerr << label << '\n'; }
    };
    std::string error, asset = "abc";
    int requests = 0;
    auto fetch = [&](const std::string& url) -> std::optional<std::string> {
        ++requests;
        if (url.ends_with("lists.json")) return manifest;
        if (url.ends_with("lists.json.minisig")) return signature;
        if (url.ends_with("list-easylist-ba7816bf8f01cfea") || url == "https://publisher.test/direct") return asset;
        return {};
    };
    constexpr int64_t now = 1800000000;
    const auto root = std::filesystem::temp_directory_path() / ("summit-list-test-" + std::to_string(getpid()));
    ListMirror disabled(root, {});
    check(!disabled.Get("easylist", fetch, now, error) && !requests && error.empty(), "disabled makes no requests");
    ListMirror mirror(root, keys);
    check(mirror.Get("easylist", fetch, now, error) == asset && requests == 3, "verified mirror");
    check(mirror.Get("easylist", fetch, now, error, {}, { asset }) == "" && requests == 3, "reuse verified local bytes");
    check(!mirror.Get("missing", fetch, now, error) && error.empty() && requests == 3, "missing list falls back");
    std::string digest;
    const std::string publisher = "https://publisher.test/direct";
    check(mirror.Get("publisher", fetch, now, error, publisher, { {}, &digest }) == asset
        && digest.size() == 64 && requests == 4, "signed digest uses built-in publisher");
    check(mirror.Get("publisher", fetch, now, error, publisher, { {}, &digest }) == ""
        && requests == 4 && digest.size() == 64, "reuse verified compiled database");
    asset = "xyz";
    check(!mirror.Get("publisher", fetch, now, error, publisher) && !error.empty(), "changed publisher bytes");
    check(mirror.Get("publisher", [](const auto& url) -> std::optional<std::string> {
        if (url == "https://alternate.test/direct") return "abc";
        return {};
    }, now, error, "https://alternate.test/direct") == "abc" && error.empty(), "alternate publisher matches signed hash");
    check(!mirror.Get("easylist", fetch, now, error) && !error.empty(), "tampered bytes");
    check(!mirror.Get("easylist", [](const auto&) { return std::nullopt; }, now, error)
        && !error.empty(), "tampered asset cannot retry unsigned");
    check(!mirror.Get("easylist", fetch, now + 604800, error) && error.empty(), "expired list falls back");
    check(!ListsManifest::Verify(manifest + " ", signature, keys, now, 0, error), "changed manifest");
    check(!ListsManifest::Verify(manifest, signature, keys, now - 3600, 0, error), "future manifest");
    check(!ListsManifest::Verify(manifest, wrongDate, keys, now, 0, error), "signed date disagrees");
    check(!ListsManifest::Verify(manifest, signature, keys, now + 604800, 0, error)
        && error.empty(), "authentic but expired");
    check(ListsManifest::Verify(manifest, signature, keys, now + 604800, 0, error, true).has_value(),
        "publisher can check the prior release after downtime");
    check(!ListSigningKeys().empty() && ListSigningKeys() != ReleaseSigningKeys(), "dedicated production key");
    check(!ListsManifest::Verify(manifest, signature, ListSigningKeys(), now, 0, error), "test key rejected in production");
    ListMirror badSignature(root, keys);
    check(!badSignature.Get("easylist", [&](const auto& url) {
        return url.ends_with(".minisig") ? std::optional<std::string>("broken") : fetch(url);
    }, now, error) && !error.empty(), "bad signature cannot downgrade");
    ListMirror stale(root, keys);
    check(!stale.Get("easylist", fetch, now + 604801, error) && error.empty(), "stale manifest falls back");
    ListMirror missingAsset(root, keys);
    check(!missingAsset.Get("easylist", [&](const auto& url) {
        return url.find("list-easylist-") == std::string::npos ? fetch(url) : std::nullopt;
    }, now, error) && error.empty(), "missing asset falls back");
    ListMirror offline(root, keys);
    check(!offline.Get("easylist", [](const auto&) { return std::nullopt; }, now, error) && error.empty(), "offline fallback");
    std::ofstream(root / "lists-issued") << now + 1;
    ListMirror rollback(root, keys);
    check(!rollback.Get("easylist", fetch, now + 2, error) && !error.empty(), "persisted rollback check");
    std::filesystem::remove_all(root);
    return failures ? 1 : 0;
}
