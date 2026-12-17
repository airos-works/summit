#include "PageProtections.h"
#include <cstdlib>
#include "PrivacyStats.h"
#include "Profile.h"
#include <algorithm>

namespace summit {
bool PageProtections::Add(const std::string& kind, const std::string& url, const std::string& list, const std::string& cname)
{
    if (kind == "parameters") {
        parameters += std::max(1, std::atoi(list.c_str()));
        return true;
    }
    if (kind == "redirect") {
        if (!url.empty() && std::find(redirectsSkipped.begin(), redirectsSkipped.end(), url) == redirectsSkipped.end()
            && redirectsSkipped.size() < kMaxReasons)
            redirectsSkipped.push_back(url);
        return true;
    }
    if (kind == "hidden") {
        ++hidden;
        // A cookie notice's own row in the panel; other lists are only named.
        if (list.rfind("summit-cookies", 0) == 0) cookieNoticeHidden = true;
        else if (!list.empty() && std::find(hidingLists.begin(), hidingLists.end(), list) == hidingLists.end()
            && hidingLists.size() < kMaxReasons)
            hidingLists.push_back(list);
        return true;
    }
    size_t* counter = kind == "blocked" ? &blocked : kind == "redirected" ? &redirected : kind == "cloaked" ? &cloaked
        : kind == "cookies" ? &cookies : kind == "https" ? &https : kind == "page" ? &pages : nullptr;
    if (!counter) return false;
    ++*counter;
    // A cookie notice list that stopped a request stopped the notice's
    // consent platform: the notice never shows.
    if (kind == "blocked" && list.rfind("summit-cookies", 0) == 0) cookieNoticeHidden = true;
    // By registrable domain: a tracker's hosts are one site.
    std::string name = RegistrableDomain(url);
    if (name.empty()) name = CrossSiteCookieSite(url);
    if (name.empty()) name = url.substr(0, url.find(':'));
    auto found = std::find_if(sites.begin(), sites.end(), [&](const Site& site) { return site.site == name; });
    if (found == sites.end()) {
        if (sites.size() >= kMaxSites) return true;
        sites.push_back({name, 0, { }});
        found = sites.end() - 1;
    }
    ++found->count;
    // The blocker's reasons are told apart by list (and alias); the others
    // have one reason each.
    const bool byList = kind == "blocked" || kind == "redirected" || kind == "cloaked" || kind == "page";
    auto reason = std::find_if(found->reasons.begin(), found->reasons.end(), [&](const Reason& known) {
        return known.kind == kind && (!byList || (known.list == list && known.cname == cname));
    });
    if (reason != found->reasons.end()) ++reason->count;
    else if (found->reasons.size() < kMaxReasons)
        found->reasons.push_back({kind, byList ? list : std::string(), kind == "cloaked" ? cname : std::string(), url, 1});
    // Most requests first: the site moves up past those it now has more than.
    while (found != sites.begin() && (found - 1)->count < found->count) {
        std::iter_swap(found, found - 1);
        --found;
    }
    return true;
}

std::string PageProtections::Reader::Description() const
{
    std::string text = Fingerprinting() ? "Possible fingerprinting · " : "";
    for (size_t i = 0; i < surfaces.size(); ++i) {
        if (i) text += ", ";
        const auto& surface = surfaces[i];
        text += surface == "webgl" ? "WebGL" : surface == "voices" ? "speech voices"
            : surface == "hardware" ? "processor count" : surface;
    }
    return text;
}

std::string PageProtections::ReadersText() const
{
    std::string text;
    for (const auto& reader : readers) {
        if (!text.empty()) text += '\n';
        text += reader.site + " — " + reader.Description();
    }
    return text;
}

bool PageProtections::AddRead(const std::string& url, const std::string& surface, bool* newAttempt)
{
    if (newAttempt) *newAttempt = false;
    static const char* const kSurfaces[] = {"canvas", "webgl", "audio", "voices", "hardware"};
    if (std::find(std::begin(kSurfaces), std::end(kSurfaces), surface) == std::end(kSurfaces)) return false;
    std::string name = RegistrableDomain(url);
    if (name.empty()) name = CrossSiteCookieSite(url);
    if (name.empty()) return false;
    auto found = std::find_if(readers.begin(), readers.end(), [&](const Reader& reader) { return reader.site == name; });
    if (found == readers.end()) {
        if (readers.size() >= kMaxSites) return true;
        readers.push_back({name, { }});
        found = readers.end() - 1;
    }
    if (std::find(found->surfaces.begin(), found->surfaces.end(), surface) == found->surfaces.end()) {
        const bool wasFingerprinting = found->Fingerprinting();
        found->surfaces.push_back(surface);
        if (newAttempt) *newAttempt = !wasFingerprinting && found->Fingerprinting();
    }
    return true;
}

size_t PageProtections::Fingerprinters() const
{
    return size_t(std::count_if(readers.begin(), readers.end(), [](const Reader& reader) { return reader.Fingerprinting(); }));
}
}
