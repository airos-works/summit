#include "core/ListsManifest.h"
#include <fstream>
#include <iostream>
#include <unistd.h>

int main()
{
    using namespace summit;
    // Signed offline by a discarded test key, unrelated to either production key.
    const std::vector<std::string> keys { "RWTnRAG8gM/QJrvIEIF3CcWWy1lLgbZS+xmT3h0Eh+qCxEztKYlHrXTC" };
    const std::string manifest = R"({"issued":1800000000,"lists":[{"name":"easylist","file":"list-easylist","size":3,"sha256":"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","fetched":1800000000,"expires":1800604800,"url":"https://example.org/list"}]})";
    const std::string signature = R"(untrusted comment: test
RUTnRAG8gM/QJiQ45Wjp8rMh8yR9tULVsVJStZUXiTD5zmqNU7mwqbqC7phi3hqBuhU5aP3YNinWiwBGfR/BKWCOlXIYgU/UpAc=
trusted comment: summit lists 2027-01-15
KspAQFYMfuPdOwbhgsJwVeVJl+G/lgjCw4iqvR5+7cQBizSIGIN/oGHTc61HoCmREtEA4O4Gjur8q1HTjL0BBw==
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
        if (url.ends_with("list-easylist")) return asset;
        return {};
    };
    constexpr int64_t now = 1800000000;
    const auto root = std::filesystem::temp_directory_path() / ("summit-list-test-" + std::to_string(getpid()));
    ListMirror disabled(root, {});
    check(!disabled.Get("easylist", fetch, now, error) && !requests && error.empty(), "disabled makes no requests");
    ListMirror mirror(root, keys);
    check(mirror.Get("easylist", fetch, now, error) == asset && requests == 3, "verified mirror");
    asset = "xyz";
    check(!mirror.Get("easylist", fetch, now, error) && !error.empty(), "tampered bytes");
    check(!mirror.Get("easylist", [](const auto&) { return std::nullopt; }, now, error)
        && !error.empty(), "tampered asset cannot retry unsigned");
    check(!mirror.Get("easylist", fetch, now + 604800, error) && error.empty(), "expired list falls back");
    check(!ListsManifest::Verify(manifest + " ", signature, keys, now, 0, error), "changed manifest");
    check(!ListsManifest::Verify(manifest, signature, keys, now - 3600, 0, error), "future manifest");
    ListMirror offline(root, keys);
    check(!offline.Get("easylist", [](const auto&) { return std::nullopt; }, now, error) && error.empty(), "offline fallback");
    std::ofstream(root / "lists-issued") << now + 1;
    ListMirror rollback(root, keys);
    check(!rollback.Get("easylist", fetch, now + 2, error) && !error.empty(), "persisted rollback check");
    std::filesystem::remove_all(root);
    return failures ? 1 : 0;
}
