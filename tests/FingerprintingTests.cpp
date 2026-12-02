#include "core/Fingerprinting.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

using namespace summit::fingerprinting;

namespace {
int failures = 0;

void Expect(bool condition, const std::string& what)
{
    if (condition) return;
    std::cerr << "FAIL: " << what << "\n";
    ++failures;
}
}

int main(int argc, char** argv)
{
    auto sites = ParseScriptSites("# comment\n\nFPCDN.io\n  adsco.re  # trailing\nbad host\nlocalhost\n.lead\nfpcdn.io\na..b\nopenfpcdn.io");
    Expect(sites == std::vector<std::string>({ "fpcdn.io", "adsco.re", "openfpcdn.io" }), "parsed sites");
    Expect(ParseScriptSites("").empty() && ParseScriptSites("#only\n").empty(), "empty lists");
    Expect(ParseScriptSites("x.example\r\n").size() == 1, "CRLF line");

    // The list Summit ships parses whole: every non-comment line is a site.
    if (argc > 1) {
        std::ifstream file(std::filesystem::path(argv[1]) / "script-sites.txt");
        std::stringstream text;
        text << file.rdbuf();
        Expect(file.good() || file.eof(), "script-sites.txt readable");
        size_t lines = 0;
        std::string line;
        while (std::getline(text, line))
            if (!line.empty() && line[0] != '#') ++lines;
        auto shipped = ParseScriptSites(text.str());
        Expect(!shipped.empty() && shipped.size() == lines, "every listed site parses (" + std::to_string(shipped.size()) + " of " + std::to_string(lines) + ")");
    }

    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "fingerprinting tests passed\n";
    return 0;
}
