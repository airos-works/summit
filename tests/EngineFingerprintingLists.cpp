#include "config.h"
#include "FingerprintingListsSummit.h"

#include <algorithm>
#include <cstdio>
#include <numeric>
#include <set>
#include <vector>

int main()
{
    for (unsigned count = 0; count <= 24; ++count) {
        std::vector<unsigned> supported(count);
        std::iota(supported.begin(), supported.end(), 0);
        std::set<std::vector<unsigned>> orders, selections;
        for (unsigned seed = 0; seed < 256; ++seed) {
            auto first = supported;
            auto second = supported;
            WebCore::orderFingerprintingListSummit(std::span { first }, seed);
            WebCore::orderFingerprintingListSummit(std::span { second }, seed);
            if (first != second || !std::is_permutation(first.begin(), first.end(), supported.begin())) {
                std::fprintf(stderr, "Unstable order or changed capabilities for %u extensions, seed %u\n", count, seed);
                return 1;
            }
            orders.insert(first);

            for (bool hasDefault : { false, true }) {
                auto voices = supported;
                auto isDefault = [=](unsigned id) { return hasDefault && id + 1 == count; };
                auto selected = WebCore::selectSpeechVoicesSummit(std::span { voices }, seed, isDefault);
                auto again = supported;
                auto repeated = WebCore::selectSpeechVoicesSummit(std::span { again }, seed, isDefault);
                if (selected != repeated || voices != again || selected != std::min(count, hasDefault ? 3u : 2u)
                    || (count && hasDefault && !isDefault(voices.front()))
                    || !std::is_permutation(voices.begin(), voices.end(), supported.begin())) {
                    std::fprintf(stderr, "Invalid voice selection for %u voices, seed %u\n", count, seed);
                    return 1;
                }
                if (hasDefault) {
                    voices.resize(selected);
                    std::sort(voices.begin(), voices.end());
                    selections.insert(voices);
                }
            }
        }
        if (count > 3 && selections.size() < 2) {
            std::fprintf(stderr, "Unvarying voice subset for %u voices\n", count);
            return 1;
        }
        if ((count > 1 && orders.size() < 2) || (count >= 8 && orders.size() < 128)) {
            std::fprintf(stderr, "Only %zu orders for %u extensions\n", orders.size(), count);
            return 1;
        }
    }
}
