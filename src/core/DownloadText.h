#pragma once
#include <cstdint>
#include <string>

namespace summit {
// What the downloads panel says about a download (the second line of its
// row), worded as Firefox's panel words it.
struct DownloadStatus {
    // Paused: stopped with its partial file, to be resumed (also one that a
    // crash cut off: interrupted).
    enum class State { Active, Paused, Succeeded, Failed, Cancelled };
    State state = State::Active;
    uint64_t received = 0;
    // -1 when the server did not say.
    int64_t expected = -1;
    // Bytes a second lately; 0 while not known.
    double rate = 0;
    // The site it came from ("example.com").
    std::string host;
    std::string error;
    // A finished download's file is no longer where it was saved.
    bool missing = false;
    // Paused: a crash stopped it; it continues from where it was (resumable)
    // or has to start over. Active: it started over, because the server sent
    // the whole file again.
    bool interrupted = false, resumable = true, restarted = false;
    // Failed: the connection was lost, and the browser continues it by
    // itself shortly (DownloadRetryDelay).
    bool reconnecting = false;
};
// Whether opening a downloaded file by name runs or installs something, or
// opens it as a local web page (#436): packages, programs, scripts, HTML and
// desktop files. Such files are confirmed before the Downloads panel opens
// them, as Chrome and Firefox warn on dangerous types.
bool RiskyToOpen(const std::string& filename);
// "512 bytes", "12.4 KiB", "3.1 MiB", "1.25 GiB".
std::string FormatByteSize(uint64_t bytes);
// "3.1 of 15.2 MiB": both in the unit of total.
std::string FormatByteProgress(uint64_t received, uint64_t total);
// "5 seconds left", "2 minutes left", "1 hour 5 minutes left".
std::string FormatTimeLeft(double seconds);
std::string DownloadStatusText(const DownloadStatus&);
// How much of the download has arrived, 0 to 1; -1 when the size is unknown.
double DownloadFraction(uint64_t received, int64_t expected);
// Whether a download that failed with the engine's error (its domain and
// code) failed for want of a working connection: one that went dead or was
// reset, a timeout, a server that could not be reached. The browser then
// continues it by itself, as other browsers do, instead of leaving it to be
// started again; other failures (a full disk, a file the server no longer
// has) stay failed.
bool IsConnectionFailure(const std::string& domain, int32_t code);
// Seconds before automatic try number attempt (0 the first) to continue a
// download that lost its connection; -1 once it has been tried enough, and it
// stays failed. Each try that brought data starts the count again.
double DownloadRetryDelay(unsigned attempt);
}
