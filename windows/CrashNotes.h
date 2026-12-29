#pragma once

#include <filesystem>

// What a crash of Summit itself leaves for the next start, which asks whether
// a report may be sent (#956; src/core/CrashReport.h).
namespace summit::win {

struct Window;

void keepCrashNotes(const std::filesystem::path& folder);
// Reads the note of an earlier run, once; nothing for private and Tor windows.
void offerCrashReport(Window&);
// Whether the window's notice bar asks about it.
bool crashReportOffered(const Window&);
// The commands of that notice.
inline constexpr auto kCrashReport = "crash-report", kNoCrashReports = "crash-never";
void crashReportAnswer(Window&, bool see);
}
