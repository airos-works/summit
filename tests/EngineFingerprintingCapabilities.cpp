#include "config.h"
#include "FingerprintingCapabilitiesSummit.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string_view>
#include <vector>

using namespace std::literals;

namespace {

bool CheckExtensions(bool webGL2)
{
    using List = std::vector<std::string_view>;
    const auto full = WebCore::protectedWebGLProfileSummit(webGL2, [](auto) { return true; });
    if (full.size() < 2 || full.front() != "WEBGL_lose_context"sv)
        return false;

    // Vary every member independently, along with optional driver features.
    // Sorting must leave just the complete profile or the safe fallback.
    std::set<List> distinct;
    for (unsigned mask = 0; mask < (1u << full.size()); ++mask) {
        List native { full.front() };
        for (unsigned i = 1; i < full.size(); ++i) {
            if (mask & (1u << i))
                native.push_back(full[i]);
        }
        const bool complete = native.size() == full.size();
        if (mask & 1) {
            native.push_back("WEBGL_compressed_texture_s3tc");
            native.push_back("WEBGL_multi_draw");
            std::reverse(native.begin(), native.end());
        }
        auto supports = [&](auto name) { return std::ranges::find(native, name) != native.end(); };
        auto profile = WebCore::protectedWebGLProfileSummit(webGL2, supports);
        if (profile.size() != (complete ? full.size() : 1) || !std::ranges::all_of(profile, supports))
            return false;
        List sorted(profile.begin(), profile.end());
        std::ranges::sort(sorted);
        distinct.insert(sorted);
    }
    return distinct.size() == 2 && WebCore::protectedWebGLProfileSummit(webGL2, [](auto) { return false; }).empty();
}

struct Voice {
    bool matches;
    bool preferred;
    bool local = true;
    bool localService() const { return local; }
    bool isDefault() const { return preferred; }
};

bool CheckVoices()
{
    Voice other { false, true }, first { true, false }, rare { true, true }, remote { true, true, false };
    std::vector<const Voice*> voices;
    auto selected = [&]() -> const Voice* {
        auto found = WebCore::protectedSpeechVoiceSummit(voices, [](auto& voice) { return voice->matches; });
        return found == voices.size() ? nullptr : voices[found];
    };
    if (selected())
        return false;
    // The platform populates the inventory after the first getVoices().
    voices = { &other };
    if (selected() != &other)
        return false;
    voices = { &other, &first, &remote };
    if (selected() != &first)
        return false;
    voices = { &first, &rare };
    if (selected() != &rare)
        return false;
    std::swap(first.preferred, rare.preferred);
    if (selected() != &first)
        return false;
    voices = { &remote };
    return !selected();
}

} // namespace

int main()
{
    if (!CheckExtensions(false) || !CheckExtensions(true)) {
        std::fputs("WebGL exposed a partial or unsupported capability set\n", stderr);
        return 1;
    }
    if (!CheckVoices()) {
        std::fputs("Incorrect local playback voice selection\n", stderr);
        return 1;
    }
}
