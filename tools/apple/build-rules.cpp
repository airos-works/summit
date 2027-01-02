// Convert Summit's bundled lists with the shared converter on the build Mac.
// iOS only needs to compile the resulting WebKit lists, one at a time.
#include "core/ContentBlocker.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace summit::contentblocker;
namespace fs = std::filesystem;

static std::string readFile(const fs::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Missing " + path.string());
    return { std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>() };
}

int main(int argc, char** argv)
{
    if (argc != 4) return 1;
    fs::path input = argv[1], output = argv[2];
    auto resources = ParseResources(readFile(input / "scriptlets.json"), readFile(input / "redirects.json"),
        readFile(input / "procedural.js"), readFile(input / "generic.js"));
    std::string exceptions;
    std::ofstream manifest(output / "TrackerRules.txt");
    for (Group group : { Group::Main, Group::Cname, Group::CookieNotices }) {
        std::vector<std::string> storage;
        std::vector<std::string_view> views;
        std::vector<bool> trusted;
        std::string prefix = GroupPrefix(group);
        for (auto& list : DefaultLists()) {
            if (list.bundled && GroupOf(list.category) == group) {
                storage.push_back(readFile(input / (list.name + ".txt")));
                trusted.push_back(list.trusted);
            }
        }
        if (storage.empty()) return 1;
        for (auto& text : storage) views.push_back(text);
        if (auto extra = SummitRules(prefix); !extra.empty()) {
            views.push_back(extra);
            trusted.push_back(false);
        }
        if (group == Group::Main) {
            for (auto text : views) exceptions += PageExceptions(text);
        } else if (!exceptions.empty()) {
            views.push_back(exceptions);
            trusted.push_back(false);
        }
        auto options = OptionsForLevel(Level::Standard);
        options.genericHiding = group == Group::CookieNotices;
        options.systemWebKit = std::string_view(argv[3]) == "iOS";
        options.resources = &resources;
        size_t written = 0;
        Convert(views, options, trusted, [&](const std::string& name, RuleList& list) {
            auto identifier = prefix + "-" + name;
            std::ofstream stream(output / (identifier + ".json"));
            stream << list.json;
            stream.close();
            if (!stream) throw std::runtime_error("Cannot write " + identifier);
            manifest << identifier << '\n';
            std::cout << identifier << ": " << list.rules << " rules, " << list.hosts << " hosts\n";
            ++written;
        });
        if (!written) return 1;
    }
    manifest.close();
    return manifest ? 0 : 1;
}
