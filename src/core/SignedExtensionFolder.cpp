#include "SignedExtensionFolder.h"
#include "ExtensionBlocklist.h"
#include "ExtensionIdentity.h"
#include "ExtensionPackage.h"
#include "ExtensionUpdate.h"
#include "WebExtensionCRXHaiku.h"
#include <ctime>
#include <fstream>
#include <stdexcept>

namespace summit {
SignedExtensionFolder StageSignedExtension(const std::filesystem::path& root, const std::filesystem::path& archive,
    const std::string& store, const std::string& expectedID, const InstalledExtension* replacing)
{
    namespace fs = std::filesystem;
    if ((store.empty() != expectedID.empty()) || (!store.empty() && store != "chrome" && store != "firefox"))
        throw std::runtime_error("Missing or invalid extension store identity.");
    if (!fs::is_regular_file(fs::symlink_status(archive)))
        throw std::runtime_error("Choose a signed extension archive.");
    ExtensionCatalog catalog(root);
    std::string error;
    auto staged = catalog.Stage(archive, error);
    if (!staged) throw std::runtime_error(error);
    const auto& path = staged->Path();
    if (!fs::is_regular_file(fs::symlink_status(path)))
        throw std::runtime_error("This archive is not a signed store package.");
    auto size = fs::file_size(path);
    if (size < 4 || size > 128 * 1024 * 1024)
        throw std::runtime_error("Invalid extension package size.");
    std::ifstream input(path, std::ios::binary);
    std::string bytes(size, '\0');
    if (!input.read(bytes.data(), size) || input.peek() != std::char_traits<char>::eof())
        throw std::runtime_error("The extension could not be read.");

    ExtensionPackageFacts facts;
    facts.storeSignatureRequired = true;
    const bool chrome = bytes.starts_with("Cr24");
    facts.store = chrome ? "chrome" : "firefox";
    if (!store.empty() && store != facts.store)
        throw std::runtime_error("The package belongs to another store.");
    size_t offset = 0;
    if (chrome) {
        auto proof = WebKit::verifyWebExtensionCRXHaiku({reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()});
        if (!proof) throw std::runtime_error("Invalid CRX3 signature.");
        facts.verifiedCRX = proof->identifier;
        offset = proof->archiveOffset;
        facts.crxHeader = std::string_view(bytes).substr(0, offset);
    }

    // Everything beside the staged archive is deleted with it. The catalog
    // owns a separate reviewed copy, independent of the selected file.
    const auto directory = path.parent_path() / "expanded";
    ExtractArchiveFolder(path, "", directory, 256 * 1024 * 1024, offset);
    if (!chrome) {
        auto proof = WebKit::verifyWebExtensionXPISignatureHaiku(directory.string());
        using Status = WebKit::WebExtensionXPISignatureHaiku::Status;
        if (proof.status != Status::Verified)
            throw std::runtime_error("Missing or invalid Mozilla signature.");
        facts.xpiSignature = "verified";
        facts.xpiSigner = proof.signer;
    }
    auto text = ReadExtensionPackageFile(directory, "manifest.json", 1024 * 1024);
    if (!text) throw std::runtime_error("Missing extension manifest.");
    auto manifest = nlohmann::json::parse(*text, nullptr, false, true);
    facts.identity = ExtensionIdentity(manifest, facts.xpiSigner, facts.verifiedCRX);
    auto problem = ExtensionPackageProblem(facts);
    if (!problem.empty()) throw std::runtime_error(problem);
    if (!expectedID.empty() && facts.identity != expectedID)
        throw std::runtime_error("The package does not match the requested extension.");
    const auto blocked = LoadExtensionBlocklist(root);
    if (auto it = blocked.find(facts.identity); it != blocked.end())
        throw std::runtime_error(ExtensionBlocklistReason(it->second));

    SignedExtensionFolder result;
    auto& entry = result.entry;
    entry.identifier = facts.identity;
    entry.name = manifest.value("name", "");
    entry.version = manifest.value("version", "");
    if (entry.name.empty() || entry.version.empty()) throw std::runtime_error("Missing extension name or version.");
    entry.source = facts.store;
    entry.unpacked = true;
    entry.autoUpdate = false;
    entry.updated = std::time(nullptr);
    if (replacing) {
        if (entry.identifier != replacing->identifier || entry.source != replacing->source)
            throw std::runtime_error("The update belongs to another extension or store.");
        if (CompareExtensionVersions(entry.version, replacing->version) <= 0)
            throw std::runtime_error("No newer version is available.");
        entry.enabled = replacing->enabled;
    } else {
        std::vector<InstalledExtension> installed;
        if (!catalog.Load(installed, error)) throw std::runtime_error(error);
        ExtensionCatalog::CheckNewIdentity(installed, entry.identifier);
    }
    entry.fingerprint = ExtensionCatalog::UnpackedFingerprint(directory);
    result.folder = catalog.Stage(directory, error);
    if (!result.folder) throw std::runtime_error(error);
    if (ExtensionCatalog::UnpackedFingerprint(result.folder->Path()) != entry.fingerprint)
        throw std::runtime_error("The reviewed extension changed while copying.");
    return result;
}
}
