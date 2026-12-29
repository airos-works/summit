#pragma once
// The letters underlined in a menu ("&Open file"), made unique among the items
// of one menu, so that a letter chooses an item rather than only moving to the
// next one that has it too. "&&" is an ampersand; what follows a tab is the
// shortcut's text.
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace summit {
namespace accesskeys {
template<typename Char> Char Lower(Char c) { return c >= 'A' && c <= 'Z' ? Char(c + 32) : c; }
template<typename Char> bool Plain(Char c) { return (Lower(c) >= 'a' && Lower(c) <= 'z') || (c >= '0' && c <= '9'); }

// Where the marker is, or npos.
template<typename Char> size_t Marker(const std::basic_string<Char>& label)
{
    for (size_t i = 0; i + 1 < label.size() && label[i] != '\t'; ++i) {
        if (label[i] != '&') continue;
        if (label[i + 1] != '&') return label[i + 1] == '\t' ? label.npos : i;
        ++i;
    }
    return label.npos;
}
}

// The first item with a letter keeps it. A later one gets another of its own
// letters, best the first of a word, or none when all are taken. Items without
// a marker, such as titles of pages, stay without. Separators are empty.
template<typename Char> void UniqueAccessKeys(std::vector<std::basic_string<Char>>& labels)
{
    using namespace accesskeys;
    std::basic_string<Char> used;
    std::vector<size_t> again;
    const auto take = [&](Char c) {
        c = Lower(c);
        if (used.find(c) != used.npos) return false;
        used += c;
        return true;
    };
    for (size_t i = 0; i < labels.size(); ++i)
        if (const auto at = Marker(labels[i]); at != labels[i].npos && !take(labels[i][at + 1])) again.push_back(i);
    for (const auto i : again) {
        auto& label = labels[i];
        label.erase(Marker(label), 1);
        const auto end = std::min(label.find(Char('\t')), label.size());
        size_t found = label.npos;
        for (const bool starts : { true, false })
            for (size_t at = 0; at < end && found == label.npos; ++at)
                if (Plain(label[at]) && (!starts || !at || label[at - 1] == ' ') && take(label[at])) found = at;
        if (found != label.npos) label.insert(found, 1, Char('&'));
    }
}
} // namespace summit
