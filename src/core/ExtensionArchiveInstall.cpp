#include "ExtensionArchiveInstall.h"
#include "ExtensionBlocklist.h"
#include "ExtensionIdentity.h"
#include "ExtensionUpdate.h"
#include <algorithm>
#include <ctime>
#include <fstream>
#include <stdexcept>

namespace summit {
using nlohmann::json;
namespace {
const json* first(const json& fields, const char* key)
{
    auto it = fields.find(key);
    if (it == fields.end() || !it->is_array() || it->empty()) return nullptr;
    return &it->front();
}

std::vector<std::string> values(const json& fields, const char* key)
{
    std::vector<std::string> result;
    auto it = fields.find(key);
    if (it == fields.end()) return result;
    if (!it->is_array()) throw std::runtime_error("Invalid extension access list.");
    for (const auto& value : *it) {
        if (!value.is_string()) throw std::runtime_error("Invalid extension access request.");
        result.push_back(value.get<std::string>());
    }
    return result;
}

ExtensionArchiveReview snapshot(const json& prepared)
{
    if (!ExtensionReplySucceeded(prepared))
        throw std::runtime_error(ExtensionReplyError(prepared));
    ExtensionArchiveReview result;
    result.token = ExtensionField(prepared, "token");
    auto& entry = result.entry;
    entry.fingerprint = ExtensionField(prepared, "fingerprint");
    if (result.token.empty() || entry.fingerprint.size() != 64
        || entry.fingerprint.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        throw std::runtime_error("WebKit did not verify the extension package.");
    return result;
}

void checkBlocked(const std::filesystem::path& root, const std::string& id)
{
    auto list = LoadExtensionBlocklist(root);
    auto it = list.find(id);
    if (it != list.end()) throw std::runtime_error(ExtensionBlocklistReason(it->second));
}

bool sitePattern(const std::string& value)
{
    return value == "<all_urls>" || value.find("://") != std::string::npos;
}
}

std::string ExtensionField(const json& fields, const char* key)
{
    const auto* value = first(fields, key);
    return value && value->is_string() ? value->get<std::string>() : std::string();
}

bool ExtensionReplySucceeded(const json& fields)
{
    const auto* code = first(fields, "error");
    return code && code->is_number() && *code == 0;
}

std::string ExtensionReplyError(const json& fields)
{
    auto description = ExtensionField(fields, "description");
    return description.empty() ? "WebKit could not complete the extension request." : description;
}

ExtensionArchiveReview ReviewExtensionArchive(const json& prepared, const std::filesystem::path& archive,
    const std::filesystem::path& root, bool developerMode, const std::vector<InstalledExtension>& catalog,
    const InstalledExtension* replaced)
{
    auto result = snapshot(prepared);
    auto& entry = result.entry;
    entry.name = ExtensionField(prepared, "name");
    entry.version = ExtensionField(prepared, "version");
    entry.package = archive.parent_path().filename().string();
    entry.installationOrder = replaced ? replaced->installationOrder : ExtensionCatalog::NextInstallationOrder(catalog);
    entry.autoUpdate = false;
    entry.updated = static_cast<int64_t>(std::time(nullptr));
    if (entry.name.empty() || entry.version.empty()) throw std::runtime_error("Missing extension name or version.");
    auto manifest = json::parse(ExtensionField(prepared, "manifest_json"), nullptr, false);
    if (!manifest.is_object()) throw std::runtime_error("Invalid extension manifest.");

    ExtensionPackageFacts facts;
    facts.verifiedCRX = ExtensionField(prepared, "verified_crx_id");
    // Unkeyed local packages keep their original installation identity
    // only when the person explicitly selects that installation to update.
    std::string fallback = "summit-" + entry.package;
    if (replaced && replaced->identifier.size() == 17 && replaced->identifier.rfind("summit-pkg-", 0) == 0)
        fallback = replaced->identifier;
    facts.identity = entry.identifier = ExtensionIdentity(manifest, fallback, facts.verifiedCRX);
    checkBlocked(root, entry.identifier);
    if (replaced) {
        if (entry.identifier != replaced->identifier)
            throw std::runtime_error("The update belongs to another extension.");
        if (CompareExtensionVersions(entry.version, replaced->version) <= 0)
            throw std::runtime_error("Choose a newer version of this extension.");
        facts.store = replaced->source;
    } else
        ExtensionCatalog::CheckNewIdentity(catalog, entry.identifier);

    std::string header;
    if (!facts.verifiedCRX.empty()) {
        std::ifstream stream(archive, std::ios::binary);
        header.resize(12 + 1024 * 1024);
        stream.read(header.data(), static_cast<std::streamsize>(header.size()));
        header.resize(static_cast<size_t>(stream.gcount()));
        if (header.empty()) throw std::runtime_error("The signed archive could not be read.");
        facts.crxHeader = header;
    }
    facts.xpiSignature = ExtensionField(prepared, "xpi_signature");
    facts.xpiSigner = ExtensionField(prepared, "xpi_signer");
    facts.xpiError = ExtensionField(prepared, "xpi_signature_error");
    if (auto problem = ExtensionPackageProblem(facts); !problem.empty()) throw std::runtime_error(problem);
    if (!facts.verifiedCRX.empty() && CRXHasWebStorePublisherProof(header)) entry.source = "chrome";
    else if (facts.xpiSignature == "verified") entry.source = "firefox";
    facts.storeSignatureRequired = !developerMode;
    if (!ExtensionPackageProblem(facts).empty())
        throw std::runtime_error("This package has no verified Chrome Web Store or Mozilla signature. "
            "Only use Developer mode for local packages you trust.");

    // The engine omits unrecognized permission names. The review names them:
    // the extension runs without what they stand for, as in other browsers.
    entry.permissions = values(prepared, "permission");
    for (const auto& permission : values(manifest, "permissions")) {
        if (!sitePattern(permission)
            && std::find(entry.permissions.begin(), entry.permissions.end(), permission) == entry.permissions.end())
            result.unrecognized.push_back(permission);
    }
    for (auto& origin : values(prepared, "origin")) {
        // Never given; the review says so.
        if (origin.rfind("file:", 0) == 0) {
            result.asksForFiles = true;
            continue;
        }
        entry.origins.push_back(std::move(origin));
    }
    result.restrictedCSP = ExtensionField(prepared, "csp_restricted") == "1";
    return result;
}

ExtensionArchiveReview RestoreExtensionArchive(const json& prepared, const std::filesystem::path& root,
    const InstalledExtension& approved)
{
    auto result = snapshot(prepared);
    checkBlocked(root, approved.identifier);
    if (!approved.blockReason.empty() && !approved.blockOverridden)
        throw std::runtime_error(approved.blockReason);
    if (approved.fingerprint != result.entry.fingerprint)
        throw std::runtime_error("The extension package has changed. Remove it and review a fresh copy.");
    result.entry = approved;
    result.entry.permissions = ExtensionStartupPermissions(values(prepared, "permission"));
    result.entry.origins.clear();
    return result;
}

json ExtensionArchiveReview::LoadRequest(const char* purpose, const ExtensionUpdateGrants* update) const
{
    return { { "op", "load" }, { "token", token }, { "purpose", purpose },
        { "uniqueIdentifier", entry.identifier }, { "expectedFingerprint", entry.fingerprint },
        { "installation", entry.package }, { "order", std::to_string(entry.installationOrder) },
        { "permissions", update ? update->permissions : entry.permissions },
        { "origins", update ? update->origins : entry.origins },
        { "allowFileURLs", false }, { "allowPrivateBrowsing", false } };
}
}
