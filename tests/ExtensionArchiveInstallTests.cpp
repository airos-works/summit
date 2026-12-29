#include "core/ExtensionArchiveInstall.h"
#include "core/ExtensionBlocklist.h"
#include <fstream>
#include <iostream>
#include <random>

using namespace summit;
using nlohmann::json;
namespace fs = std::filesystem;
static unsigned checks, failures;
#define CHECK(value) do { ++checks; if (!(value)) { ++failures; std::cerr << __LINE__ << ": " #value "\n"; } } while (0)

template<class Operation> bool refused(Operation operation)
{
    try { operation(); } catch (const std::runtime_error&) { return true; }
    return false;
}

int main()
{
    auto root = fs::temp_directory_path() / ("SummitArchiveTest-" + std::to_string(std::random_device()()));
    if (!fs::create_directory(root)) return 1;
    auto source = root / fs::path(u8"Brûlée.zip");
    auto catalogRoot = root / fs::path(u8"Prøfile");
    ExtensionCatalog catalog(catalogRoot);
    std::vector<InstalledExtension> entries;
    std::string error;
    // Exercise the transport and catalog with synthetic WebKit responses.
    // Real ZIP and signature verification runs in the browser fixture.
    const std::string contents("PK\3\4\0abc", 8);
    std::ofstream(source, std::ios::binary).write(contents.data(), contents.size());
    CHECK(catalog.Load(entries, error) && entries.empty());
    auto staged = catalog.Stage(source, error);
    if (!staged) { std::cerr << error << "\n"; fs::remove_all(root); return 1; }
    std::ofstream(source, std::ios::binary) << "replacement";
    std::ifstream input(staged->Path(), std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(input), {}) == contents);
    input.close();
#ifdef _WIN32
    CHECK(!catalog.Stage(root, error));
    CHECK(!std::ofstream(staged->Path(), std::ios::binary | std::ios::app));
    CHECK(refused([&] { ExtensionCatalog::CheckNewIdentity(entries, "CON.txt"); }));
    CHECK(refused([&] { ExtensionCatalog::CheckNewIdentity(entries, "sample."); }));
    auto oversized = root / "oversized.zip";
    std::ofstream(oversized).close();
    fs::resize_file(oversized, 128 * 1024 * 1024 + 1);
    CHECK(!catalog.Stage(oversized, error));
#endif
    auto cancelled = catalog.Stage(source, error);
    auto temporary = cancelled->Path();
    cancelled.reset();
    CHECK(!fs::exists(temporary));

    const std::string id = "test@example.org";
    json manifest = { { "manifest_version", 3 }, { "permissions", { "storage" } } };
    manifest["browser_specific_settings"]["gecko"]["id"] = id;
    json prepared = {
        { "error", { 0 } }, { "token", { "receipt" } }, { "fingerprint", { std::string(64, 'a') } },
        { "name", { "Test" } }, { "version", { "1.0" } }, { "manifest_json", { manifest.dump() } },
        { "permission", { "storage" } }, { "origin", { "https://example.org/*" } }
    };
    auto review = [&](const json& message, bool developerMode = false, const InstalledExtension* replaced = nullptr) {
        return ReviewExtensionArchive(message, staged->Path(), catalogRoot, developerMode, entries, replaced);
    };
    CHECK(!ExtensionReplySucceeded(json::object()));
    CHECK(refused([&] { review(prepared); }));
    CHECK(review(prepared, true).entry.source.empty());
    auto wrong = prepared;
    wrong["xpi_signature"] = { "invalid" };
    CHECK(refused([&] { review(wrong, true); }));
    wrong["xpi_signature"] = { "verified" };
    wrong["xpi_signer"] = { "other@example.org" };
    CHECK(refused([&] { review(wrong, true); }));
    wrong = prepared;
    wrong.erase("permission");
    CHECK(review(wrong, true).unrecognized == std::vector<std::string> { "storage" } && review(wrong, true).entry.permissions.empty());
    wrong = prepared;
    // Installed without the files of the computer, and the review says so.
    wrong["origin"] = { "file:///*", "https://example.org/*" };
    CHECK(review(wrong, true).asksForFiles && review(wrong, true).entry.origins == std::vector<std::string> { "https://example.org/*" });
    CHECK(!review(prepared, true).asksForFiles && review(prepared, true).unrecognized.empty());
    wrong = prepared;
    wrong["error"] = { -1 };
    CHECK(refused([&] { review(wrong, true); }));
    wrong = prepared;
    wrong["verified_crx_id"] = { std::string(32, 'a') };
    CHECK(SaveExtensionBlocklist(catalogRoot, std::string(32, 'a') + "\n", error));
    CHECK(refused([&] { review(wrong, true); }));

    auto signedPackage = prepared;
    signedPackage["xpi_signature"] = { "verified" };
    signedPackage["xpi_signer"] = { id };
    auto first = review(signedPackage);
    CHECK(first.entry.identifier == id && first.entry.source == "firefox");
    auto approved = first.LoadRequest("approved");
    CHECK(approved.at("expectedFingerprint") == first.entry.fingerprint && approved.at("token") == "receipt");
    CHECK(approved.at("origins").size() == 1 && approved.at("permissions").size() == 1);
    CHECK(approved.at("allowFileURLs") == false && approved.at("allowPrivateBrowsing") == false);
    CHECK(catalog.Install(*staged, first.entry, error));
    CHECK(catalog.Load(entries, error) && entries.size() == 1);
#ifdef _WIN32
    CHECK(refused([&] { ExtensionCatalog::CheckNewIdentity(entries, "Test@Example.org"); }));
#endif
    CHECK(refused([&] { review(signedPackage); }));
    CHECK(refused([&] { review(signedPackage, true, &entries.at(0)); }));
    auto restore = RestoreExtensionArchive(signedPackage, catalogRoot, entries.at(0));
    CHECK(restore.LoadRequest("startup").at("origins").empty());
    wrong = signedPackage;
    wrong["fingerprint"] = { std::string(64, 'b') };
    CHECK(refused([&] { RestoreExtensionArchive(wrong, catalogRoot, entries.at(0)); }));
    CHECK(catalog.SetEnabled(id, false, error));
    CHECK(catalog.Load(entries, error) && !entries.at(0).enabled);
    CHECK(catalog.SetEnabled(id, true, error));
    CHECK(catalog.Load(entries, error) && entries.at(0).enabled);
    auto old = entries.at(0);
    staged = catalog.Stage(source, error);
    prepared["version"] = { "2.0" };
    CHECK(refused([&] { review(prepared, true, &old); }));
    wrong["version"] = { "2.0" };
    wrong["permission"].push_back("tabs");
    auto update = review(wrong, false, &old);
    auto grants = ExtensionGrantsForUpdate(old, update.entry.permissions, update.entry.origins, {});
    auto request = update.LoadRequest("extensionUpdate", &grants);
    CHECK(request.at("permissions") == json::array({ "tabs" }) && request.at("origins").empty());
    CHECK(catalog.Replace(*staged, update.entry, error));
    CHECK(catalog.Load(entries, error) && entries.at(0).version == "2.0" && entries.at(0).installationOrder == old.installationOrder);
    CHECK(catalog.RemovePackage(old.package, error));
    CHECK(!catalog.RemovePackage(entries.at(0).package, error));
    CHECK(catalog.Forget(id, error));
    CHECK(catalog.RemovePackage(entries.at(0).package, error));
    CHECK(catalog.Load(entries, error) && entries.empty());
    fs::remove_all(root);
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures ? 1 : 0;
}
