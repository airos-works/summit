#pragma once
// !bangs (#624): "!w summit" opens Wikipedia's search for "summit" without a
// search engine in between. The list is Kagi's (resources/bangs, MIT),
// shipped with Summit and read on the device: looking a bang up makes no
// connection. ResolveAddress (Address.h) applies them; docs/bangs.md.
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::bangs {
// How to read the bundled list (resources/bangs/bangs.tsv): each front end
// gives its resource. It is read and indexed the first time a bang is
// looked up, not at start.
void SetListLoader(std::function<std::string()> load);
// Preferences › Search: bangs on or off, and whether AI answer services
// ("!chatgpt", "!perplexity": Kagi's "AI Chatbots") count as bangs.
void Configure(bool enabled, bool aiAnswers);
bool Enabled();

// Whether a bookmark keyword or a search engine's keyword owns a word as
// typed ("!w"): such a word is the keyword's, never a bang.
using Reserved = std::function<bool(std::string_view word)>;

struct Bang {
    std::string trigger; // without "!", in lower case
    std::string name;    // the site's name
    // Where it goes; or, for a site search Kagi runs on its own engine
    // ("!4chan" is "… site:4chan.org"), empty, and `search` is the text to
    // search for with the user's engine.
    std::string url, search;
};

// The first "!trigger" word of the text (at the start, at the end or after
// a space) that is a bang, with the rest of the text as its query: percent-
// encoded into the bang's address, or with no query the site itself, as the
// list's format flags say.
std::optional<Bang> Resolve(std::string_view text, const Reserved& reserved = {});

// The bang that searches a site, for "Tab to search" (SiteSearch.h): by host
// ("youtube.com", without "www."; "wikipedia.org" is also its English site).
struct SiteBang {
    std::string trigger, name;
};
std::optional<SiteBang> ForHost(std::string_view host);

struct Match {
    std::string trigger, name, host;
    // The text with this trigger in place of the one being typed.
    std::string fill;
};
// While a bang is typed ("!g", the last word): up to `limit` of the bangs
// whose trigger starts with it, shortest first.
std::vector<Match> Suggest(std::string_view text, size_t limit);
}
