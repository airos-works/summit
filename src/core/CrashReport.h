#pragma once
// After a crash (#956): what a crashed process left behind is read at the next
// start, Summit asks once whether to send it, and nothing leaves the computer
// unless the person opens the form (its address carries the report to GitHub).
//
// A crashed process can do little, so its handler writes a plain note: numbers,
// and the system's list of the program's files in memory. The report is made
// of that note here. It has code addresses by program file ("libWPEWebKit+0x…"),
// the kind of fault and versions; never memory, page addresses, titles, or a
// path of this computer.
//
// The note's lines, in any order, the last one "end" (without it the note was
// cut short and counts for nothing):
//   summit-crash 1
//   version 0.1.0, WebKit 2.51.1   (the crashed Summit's own; optional)
//   signal 11            (Windows: "code c0000005")
//   address 7f00…        (hexadecimal, of a bad memory access; optional)
//   frame 7f00…          (the crashed thread's, the innermost first)
//   map START-END PERMISSIONS OFFSET DEVICE INODE PATH   (as in /proc/PID/maps)
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::crash {

struct Report {
    std::string version;
    int signal = 0;
    uint32_t code = 0; // Windows' exception code
    std::string exception; // the class of a Java or Kotlin exception; never its message
    std::vector<std::string> frames; // "libWPEWebKit-2.0.so.1+0x1a2b"
    bool page = false; // not Summit itself but a page's process; said by the platform
};

// Said by the platform: the version now, for a note without one, and
// "Fedora Linux 43, x86_64, summit-gnome".
struct About {
    std::string version, system;
};

std::optional<Report> Parse(std::string_view note);

// "SIGSEGV (bad memory access)"
std::string Fault(const Report&);
// The whole report, as the question shows it and the form gets it.
std::string Text(const Report&, const About&);
// GitHub's form for a new issue with the report filled in, within the length
// GitHub takes.
std::string IssueURL(const Report&, const About&);

// The newest note of a folder ("crash-*.note"), when it is whole. All of them
// are removed, so that a crash is asked about once.
std::optional<Report> Take(const std::filesystem::path& folder);

// The question's words, the same on every platform.
inline constexpr const char* kTitle = "Summit ended unexpectedly";
inline constexpr const char* kPageTitle = "A page ended unexpectedly";
inline constexpr const char* kQuestion = "Send this report to Summit's developers? The form that opens is on GitHub and has the report in it already; once you submit the form, "
    "anyone can read it. The report holds no addresses, titles or contents of pages.";
inline constexpr const char* kSend = "Open the Form…";
inline constexpr const char* kDontSend = "Don't Send";
inline constexpr const char* kNeverAsk = "Don't ask again";

} // namespace summit::crash
