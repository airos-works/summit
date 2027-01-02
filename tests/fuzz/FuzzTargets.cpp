#include "FuzzTargets.h"
#include "../../windows/PendingPage.h"
#include "core/Address.h"
#include "core/BookmarkIO.h"
#include "core/BrowserImportParts.h"
#include "core/Calculator.h"
#include "core/CertificateRevocations.h"
#include "core/ContentBlocker.h"
#include "core/DevToolsFormat.h"
#include "core/DownloadHistory.h"
#include "core/ExtensionBlocklist.h"
#include "core/ExtensionPackage.h"
#include "core/ExtensionUpdate.h"
#include "core/ExtensionStore.h"
#include "core/Favicon.h"
#include "core/PrintPaper.h"
#include "core/NetworkSettings.h"
#include "core/SiteForgetting.h"
#include "core/FeedPages.h"
#include "core/Feeds.h"
#include "core/HTMLCharacterReferences.h"
#include "core/LinkPrivacy.h"
#include "core/LiveFolders.h"
#include "core/Mcp.h"
#include "core/PageLinks.h"
#include "core/PageTweaks.h"
#include "core/PageWatch.h"
#include "core/SidebarImport.h"
#include "core/ReleaseSignature.h"
#include "core/SafeBrowsing.h"
#include "core/SyncVault.h"
#include "core/SavedDetails.h"
#include "core/TranslationModels.h"
#include "core/UpdateCheck.h"
#include "core/WebAppManifest.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>

namespace summit::fuzz {
void Broken(const char* promise)
{
    std::fprintf(stderr, "broken promise: %s\n", promise);
    std::fflush(stderr);
    std::abort();
}

namespace {
const std::string kBase = "https://example.com/dir/page";

void NeedImage(const Image& image)
{
    if (!image.Empty() && image.rgba.size() != static_cast<size_t>(image.width) * static_cast<size_t>(image.height) * 4)
        Broken("a decoded image has as many pixels as its size says");
}

void Bookmarks(std::string_view input)
{
    std::string error;
    BookmarkNode html, json;
    ParseNetscapeBookmarks(input, html, error);
    NetscapeBookmarksSource(input);
    ParseChromeBookmarks(input, json, error);
    BookmarkNode ardia;
    importing::ParseArdiaBookmarks(input, ardia);
}

void PageTweakFile(std::string_view input)
{
    const auto file = ReadPageTweakFile(input);
    if (!file) return;
    if (file->tweak.runScript || file->tweak.runInPrivate) Broken("a script of a file is not allowed to run");
    const auto sheet = PageTweakStyleSheet(file->tweak);
    if (sheet.find("url(") != sheet.npos || sheet.find("@import") != sheet.npos) Broken("a style sheet loads nothing");
    const auto again = ReadPageTweakFile(WritePageTweakFile(file->host, file->tweak));
    if (!again || again->tweak.tint != file->tweak.tint) Broken("what was read can be written");
}

void Sessions(std::string_view input)
{
    std::vector<importing::Window> windows;
    importing::ParseChromiumSession(input, windows);
    importing::ParseFirefoxSession(input, windows);
    // Exercise the Zen reader directly so mutations reach its JSON fields.
    importing::ParseZenSidebar(input);
    importing::ParseArdiaSession(input, windows);
    importing::ParseFalkonSession(input, windows);
    constexpr size_t kSize = 4096;
    if (auto block = importing::DecodeLz4(input, kSize); block && block->size() > kSize)
        Broken("an LZ4 block is no larger than announced");
}

void FilterList(std::string_view input)
{
    contentblocker::ParseListInfo(input);
    contentblocker::PageExceptions(input);
    contentblocker::Convert({ input }, { });
    contentblocker::HostIndex hosts;
    hosts.Build({ { "list", input } });
    hosts.ListFor("www.ads.example");
    contentblocker::BlockedHosts({ input });
    contentblocker::DocumentBlocks pages;
    pages.Build({ { "list", input } });
    pages.ListFor("https://ads.example/");
}

void CharacterReferences(std::string_view input)
{
    using namespace references;
    for (auto context : {Context::Text, Context::Attribute, Context::XML}) {
        auto text = Decode(input, context);
        if (input.find('&') == input.npos && text != input)
            Broken("text without a character reference is unchanged");
    }
}

void FeedDocument(std::string_view input)
{
    ParseFeed(input, kBase);
    ParseOPML(input);
    ParseFeedsPageLink(input);
}

void FeedHTML(std::string_view input)
{
    auto html = SanitizeFeedHTML(input, kBase);
    std::transform(html.begin(), html.end(), html.begin(), [](unsigned char c) { return c < 128 ? static_cast<char>(std::tolower(c)) : c; });
    for (auto tag : { "<script", "<iframe", "<object", "<embed", "<style", "<form", "<base", "<meta", "<link" }) {
        if (html.find(tag) != std::string::npos)
            Broken("sanitized feed HTML has no active elements");
    }
    FeedPlainText(input);
}

void Zip(std::string_view input)
{
    constexpr size_t kLimit = 1 << 20;
    for (auto name : { "manifest.json", "a" }) {
        if (auto member = ReadZipMember(input, name, kLimit); member && member->size() > kLimit)
            Broken("a ZIP member is no larger than the limit");
    }
}

void ExtensionManifest(std::string_view input)
{
    ParseExtensionOverrides(std::string(input), "webkit-extension://id/", "id");
    const auto manifest = nlohmann::json::parse(input, nullptr, false);
    const std::string chrome(32, 'a');
    ExtensionUpdateSource(manifest, chrome, chrome);
    ExtensionUpdateSource(manifest, "a@example.com", "");
    ParseExtensionBlocklist(input);
}

// The answers of GitHub and the extension stores.
void Updates(std::string_view input)
{
    const std::string text(input);
    std::string error;
    ParseExtensionStoreURL(input);
    try { ParseFirefoxStoreFile(input); } catch (const std::runtime_error&) { }
    ParseRelease(text, error);
    ParseComparison(text, error);
    ParseChecksums(input);
    ParseWindowsInstaller(input, "1.0");
    ParseAndroidInstaller(input, "arm64-v8a");
    ParsePackageInfo(input);
    ParseVersionedPackage(input);
    const std::string chrome(32, 'a');
    ChromeUpdateCheckVersion(text, chrome);
    ChromeUpdateCheckVerdict(text, chrome);
    CompareExtensionVersions(text, "1.2.3b4");
}

void LiveFolder(std::string_view input)
{
    live::Folder query;
    query.list = live::List::Query;
    query.query = input.substr(0, 256);
    live::RequestURL(query);
    for (auto service : { live::Service::GitHub, live::Service::GitLab }) {
        live::Folder folder;
        folder.service = service;
        live::State state;
        live::Read(folder, state, 200, input, 1000);
    }
}

void Icon(std::string_view input)
{
    Image image;
    if (IsIco(input)) {
        auto entry = SelectIcoEntry(input);
        if (entry.kind == IcoEntryKind::DIB && DecodeDIB(entry.bytes, image))
            NeedImage(image);
    }
    Image bare;
    if (DecodeDIB(input, bare))
        NeedImage(bare);
}

void Svg(std::string_view input)
{
    Image image;
    if (IsSvg(input) && RasterizeSvg(input, 32, image))
        NeedImage(image);
}

void WebApp(std::string_view input)
{
    PlanWebApp(std::string(input));
}

void ArcSidebar(std::string_view input)
{
    for (const auto& sidebar : { importing::ParseSidebar(input), importing::ParseSidebarList(input) }) {
        if (!sidebar) continue;
        Profile profile;
        profile.pinsKept = true;
        const auto stored = importing::StoreSidebar(profile, *sidebar);
        for (const auto& [id, pin] : profile.pins)
            if (!pin.folder && !pin.url.starts_with("http://") && !pin.url.starts_with("https://")) Broken("a pin must be a web page");
        importing::UndoSidebar(profile, stored);
        if (!profile.pins.empty() || !profile.spaces.empty()) Broken("Undo must take out all of it");
    }
}

void Calculator(std::string_view input)
{
    if (auto value = Evaluate(input); value && !std::isfinite(*value))
        Broken("arithmetic result must be finite");
    if (auto text = Calculate(input); text && !Evaluate(*text))
        Broken("a displayed number must parse as a number");
    if (const auto amount = pagewatch::ParseAmount(input); amount && !(std::isfinite(*amount) && *amount >= 0))
        Broken("a price is a number");
    if (auto converted = ConvertUnits(input)) {
        auto space = converted->find(' ');
        if (space == converted->npos || space + 1 == converted->size() || !Evaluate(converted->substr(0, space)))
            Broken("a conversion must have a number and a unit");
    }
}

void PrintPaper(std::string_view input)
{
    struct { double width, height; } paper { 595.28, 841.89 };
    printing::ApplySize(input, paper);
}

void URLs(std::string_view input)
{
    if (auto bytes = linkprivacy::Base64Decode(input); bytes && linkprivacy::Base64Decode(Base64(*bytes)) != bytes)
        Broken("decoded bytes must survive canonical base64 encoding");
    auto cleaned = linkprivacy::ForSharing(nullptr, input);
    if (linkprivacy::RemoveParameters(cleaned, { "utm_*", "fbclid" }) && !linkprivacy::HostOf(input).empty())
        Broken("a clean web link has no campaign or click identifiers");
    network::PrivateProxy(input);
    forgetting::ClearsPermission({ "example.org" }, input);
    std::string text(input);
    auto markdown = MarkdownLink(input, input);
    if (markdown.find_first_of("\r\n\0", 0, 3) != markdown.npos)
        Broken("a copied Markdown link must fit on one clipboard line");
    ResolveAddress(input);
    ResolveURL(kBase, text);
    ResolveURL(text, "../x?y#z");
    InWebAppScope(kBase, text);
    LauncherName(text);
    if (auto canonical = safebrowsing::Canonicalize(input))
        (void)canonical;
    safebrowsing::LineExpression(input);
    safebrowsing::ParseList(input);
}

void McpRequest(std::string_view input)
{
    static mcp::Server server("fuzz", "1", "");
    server.Handle(std::string(input));
}

void Signed(std::string_view input)
{
    revocations::Parse(input, 123);
    if (revocations::Verify(input, 123))
        Broken("only a signed revocation list is accepted");
}

void DetailMessages(std::string_view input)
{
    Profile profile;
    FormHistory forms({}, false);
    for (bool passwords : {true, false})
        sync::WebDetailRequest(profile, forms, sync::Logins | sync::Forms, "https://example.org/", true, false, passwords, input);
}

void SyncRecord(std::string_view input)
{
    static const std::string vault(64, 'a');
    static sync::VaultKey key;
    static const bool ready = [] { key.Import(std::string(sync::VaultKey::kKeySize, 'k'), vault, false); return true; }();
    (void)ready;
    try {
        key.Open("record", input);
    } catch (const sync::Error&) {
        return;
    }
    Broken("only records sealed with the key open");
}

void Models(std::string_view input)
{
    ReadTranslationModels(std::string(input));
}

void Format(std::string_view input)
{
    using namespace devtools;
    std::string once, twice;
    if (FormatJSON(input, once) && (!FormatJSON(once, twice) || once != twice))
        Broken("formatted JSON formats to itself");
    FormatXML(input);
    FormatHTML(input);
    FormatJavaScript(input);
    DetectBodyKind("", input);
    auto valid = ValidUTF8(input);
    if (ValidUTF8(valid) != valid)
        Broken("valid UTF-8 stays as it is");
}

void Disposition(std::string_view input)
{
    if (IsAttachmentDisposition(input) && input.substr(0, input.find(';')).size() < 10)
        Broken("Attachment disposition requires a complete token");
}

void SourceMaps(std::string_view input)
{
    devtools::SourceMap map;
    std::string error;
    devtools::ParseSourceMap(input, kBase, map, error);
}

void PendingPage(std::string_view input)
{
    const auto listed = SessionStateWithoutPendingPage(std::string(input));
    if (listed.empty()) return;
    if (!listed.ends_with("\xff\xff\xff\xff") || !input.starts_with(std::string_view(listed).substr(0, listed.size() - 4)))
        Broken("a saved back list only loses its end");
    if (SessionStateWithoutPendingPage(listed) != listed)
        Broken("a saved back list without a page on its way stays as it is");
}
}

const std::vector<Target>& Targets()
{
    static const std::vector<Target> targets {
        { "detail-messages", DetailMessages }, { "disposition", Disposition },
        { "bookmarks", Bookmarks }, { "sessions", Sessions }, { "filter-list", FilterList }, { "feed", FeedDocument },
        { "character-references", CharacterReferences }, { "feed-html", FeedHTML }, { "zip", Zip }, { "extension-manifest", ExtensionManifest }, { "icon", Icon },
        { "svg", Svg }, { "web-app", WebApp }, { "urls", URLs }, { "print-paper", PrintPaper }, { "mcp", McpRequest }, { "signed", Signed },
        { "sync-record", SyncRecord }, { "translation-models", Models }, { "format", Format }, { "source-map", SourceMaps },
        { "updates", Updates }, { "page-tweaks", PageTweakFile }, { "live-folder", LiveFolder }, { "arc-sidebar", ArcSidebar }, { "calculator", Calculator },
        { "pending-page", PendingPage },
    };
    return targets;
}
}
