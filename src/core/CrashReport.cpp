#include "CrashReport.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>

namespace summit::crash {
namespace {

constexpr size_t kMostFrames = 64;
constexpr size_t kLongestNote = 4 * 1024 * 1024; // a browser maps thousands of files
constexpr size_t kLongestURL = 6000; // GitHub answers longer ones with an error

std::string_view Word(std::string_view& line)
{
    const auto start = std::min(line.find_first_not_of(" \t"), line.size());
    line.remove_prefix(start);
    const auto word = line.substr(0, line.find_first_of(" \t"));
    line.remove_prefix(word.size());
    return word;
}

template<typename Number> std::optional<Number> Read(std::string_view text, int base)
{
    Number number {};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number, base);
    if (error != std::errc() || end != text.data() + text.size() || text.empty()) return std::nullopt;
    return number;
}

std::string Hex(uint64_t number)
{
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llx", static_cast<unsigned long long>(number));
    return text;
}

// A file's name for the report. Only files that are programs' code: another
// mapped file (a font, a document) can be named by the person.
std::string ProgramName(std::string_view path)
{
    if (path.ends_with(" (deleted)")) path.remove_suffix(10); // replaced by an update meanwhile
    if (const auto slash = path.find_last_of("/\\"); slash != std::string_view::npos) path.remove_prefix(slash + 1);
    std::string name;
    for (char c : path.substr(0, 80))
        name += (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '_' || c == '+' ? c : '?';
    return name;
}

struct Mapping {
    uint64_t start = 0, end = 0;
    bool code = false;
    std::string path;
};

std::string Encode(std::string_view text)
{
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string encoded;
    for (unsigned char c : text) {
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_' || c == '.' || c == '~') encoded += static_cast<char>(c);
        else {
            encoded += '%';
            encoded += digits[c >> 4];
            encoded += digits[c & 15];
        }
    }
    return encoded;
}

std::string TextOf(const Report& report, const About& about, size_t frames)
{
    std::string text = "Summit " + (report.version.empty() ? about.version : report.version) + "\n" + about.system + "\n" + (report.page ? "A page's process\n" : "") + Fault(report) + "\n";
    if (report.frames.empty()) text += "No code addresses were found.\n";
    for (size_t i = 0; i < std::min(frames, report.frames.size()); ++i) text += "#" + std::to_string(i) + " " + report.frames[i] + "\n";
    if (frames < report.frames.size()) text += "(" + std::to_string(report.frames.size() - frames) + " more)\n";
    return text;
}

} // namespace

std::optional<Report> Parse(std::string_view note)
{
    Report report;
    bool begun = false, ended = false;
    std::vector<uint64_t> addresses;
    std::vector<Mapping> mappings;
    while (!note.empty()) {
        auto line = note.substr(0, note.find('\n'));
        note.remove_prefix(std::min(note.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto kind = Word(line);
        if (kind == "summit-crash") begun = Word(line) == "1";
        else if (kind == "end") ended = true;
        else if (kind == "version") {
            for (char c : line.substr(0, 80))
                if (static_cast<unsigned char>(c) >= 0x20 && static_cast<unsigned char>(c) < 0x7f && c != '`' && (c != ' ' || !report.version.empty())) report.version += c;
        } else if (kind == "signal") report.signal = Read<int>(Word(line), 10).value_or(0);
        else if (kind == "code") report.code = Read<uint32_t>(Word(line), 16).value_or(0);
        else if (kind == "frame") {
            if (const auto address = Read<uint64_t>(Word(line), 16); address && addresses.size() < kMostFrames) addresses.push_back(*address);
        } else if (kind == "map") {
            const auto range = Word(line);
            const auto dash = range.find('-');
            if (dash == std::string_view::npos) continue;
            const auto start = Read<uint64_t>(range.substr(0, dash), 16), end = Read<uint64_t>(range.substr(dash + 1), 16);
            const auto permissions = Word(line);
            Word(line), Word(line), Word(line);
            line.remove_prefix(std::min(line.find_first_not_of(' '), line.size()));
            if (start && end && *start < *end && !line.empty()) mappings.push_back({ *start, *end, permissions.find('x') != std::string_view::npos, std::string(line) });
        }
    }
    if (!begun || !ended || (!report.signal && !report.code)) return std::nullopt;
    // Where each file begins in memory: a frame is named by its distance.
    std::map<std::string, uint64_t> bases;
    for (const auto& mapping : mappings) {
        const auto [place, added] = bases.emplace(mapping.path, mapping.start);
        if (!added) place->second = std::min(place->second, mapping.start);
    }
    for (const auto address : addresses) {
        const auto in = std::find_if(mappings.begin(), mappings.end(), [&](const auto& m) { return m.code && address >= m.start && address < m.end; });
        // A place in no file says nothing to a reader but could be data.
        report.frames.push_back(in == mappings.end() || in->path.front() == '[' ? "(no file)" : ProgramName(in->path) + "+" + Hex(address - bases[in->path]));
    }
    return report;
}

std::string Fault(const Report& report)
{
    if (!report.exception.empty()) return "Exception " + report.exception;
    if (report.code) {
        const char* meaning = report.code == 0xc0000005 ? " (bad memory access)" : report.code == 0xc00000fd ? " (stack overflow)"
            : report.code == 0xc000001d ? " (illegal instruction)" : report.code == 0x80000003 ? " (a check of the program failed)" : "";
        return "Exception " + Hex(report.code) + meaning;
    }
    // By number: the reader may be another system than the writer.
    switch (report.signal) {
    case 4: return "SIGILL (illegal instruction, or a check of the program failed)";
    case 5: return "SIGTRAP (a check of the program failed)";
    case 6: return "SIGABRT (the program stopped itself)";
    case 7: return "SIGBUS (bad memory access)";
    case 8: return "SIGFPE (arithmetic error)";
    case 11: return "SIGSEGV (bad memory access)";
    case 31: return "SIGSYS (a system call that is not allowed)";
    }
    return "Signal " + std::to_string(report.signal);
}

std::string Text(const Report& report, const About& about)
{
    return TextOf(report, about, report.frames.size());
}

std::string IssueURL(const Report& report, const About& about)
{
    const auto fault = Fault(report);
    // Filed under the first frame of Summit's or the engine's own code.
    std::string at;
    for (const auto& frame : report.frames) {
        if (!frame.starts_with("libWPEWebKit") && !frame.starts_with("summit") && !frame.starts_with("Summit") && !frame.starts_with("libsummit") && !frame.starts_with("works.airos.summit") && !frame.starts_with("WebKit")) continue;
        at = " in " + frame;
        break;
    }
    const auto prefix = "https://github.com/airos-works/summit/issues/new?labels=bug&title=" + Encode((report.page ? "Page crash: " : "Crash: ") + fault.substr(0, fault.find(" (")) + at) + "&body=";
    for (size_t frames = report.frames.size();; --frames) {
        const auto url = prefix + Encode("**What I was doing:** \n\n```\n" + TextOf(report, about, frames) + "```\n");
        if (url.size() <= kLongestURL || !frames) return url;
    }
}

std::optional<Report> Take(const std::filesystem::path& folder)
{
    std::error_code error;
    std::filesystem::path newest;
    std::filesystem::file_time_type written;
    std::vector<std::filesystem::path> notes;
    for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
        const auto& path = entry->path();
        std::error_code ignored;
        if (!path.filename().u8string().starts_with(u8"crash-") || path.extension() != ".note" || !entry->is_regular_file(ignored)) continue;
        notes.push_back(path);
        const auto time = entry->last_write_time(ignored);
        if (newest.empty() || time > written) {
            newest = path;
            written = time;
        }
    }
    std::string text;
    if (!newest.empty() && std::filesystem::file_size(newest, error) <= kLongestNote) {
        std::ifstream file(newest, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(file), { });
    }
    for (const auto& path : notes) std::filesystem::remove(path, error);
    return Parse(text);
}

} // namespace summit::crash
