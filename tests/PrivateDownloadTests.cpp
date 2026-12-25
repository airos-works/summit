// A private window's download while it runs (linux/common/PrivateDownload,
// #787, #788).
#include "common/PrivateDownload.h"
#include "TestPosix.h"

#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <sys/resource.h>
#include <sys/wait.h>
#include <sys/xattr.h>

using summit::desktop::PrivateDownload;
namespace fs = std::filesystem;

namespace {

int gFailures = 0;

void Check(bool condition, const char* what)
{
    if (!condition) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++gFailures;
    }
}

void Write(const fs::path& path, const std::string& text) { std::ofstream(path) << text; }

std::string Read(const fs::path& path)
{
    std::stringstream text;
    text << std::ifstream(path).rdbuf();
    return text.str();
}

size_t Count(const fs::path& folder)
{
    size_t count = 0;
    for ([[maybe_unused]] const auto& entry : fs::directory_iterator(folder))
        ++count;
    return count;
}

} // namespace

int main()
{
    const fs::path root = summit::MakeTestFolder("summit-private-download");
    if (root.empty()) return 1;
    const fs::path downloads = root / "Downloads", other = root / "Other";
    fs::create_directories(downloads);
    fs::create_directories(other);
    std::string error;

    {
        const auto requested = other / (std::string(237, 'x') + ".pdf");
        const auto next = summit::desktop::NumberedFile(requested, 2);
        Check(next == other / (std::string(236, 'x') + " (2).pdf"), "reserve space for the counter and the temporary suffix");
        const auto partial = next.string() + ".wkdownload";
        Write(partial, "bytes");
        Check(Read(partial) == "bytes", "the network process can create the numbered partial file");
        std::error_code ignored;
        fs::remove(partial, ignored);

        const auto longName = other / (std::string(239, 'a') + "海.pdf");
        Check(summit::desktop::NumberedFile(longName, 1) == other / (std::string(239, 'a') + ".pdf"),
            "an initial suggestion leaves room for the partial file");
        auto item = PrivateDownload::Create(other);
        Write(item->file(), "saved");
        Check(item->keep(longName, true, error) == longName && Read(longName) == "saved", "an explicit file choice stays intact");
        fs::remove(longName);
    }

    {
        auto one = PrivateDownload::Create(downloads);
        Check(one != nullptr, "a folder is made");
        Check(one->file().string().find("secret") == std::string::npos && one->file().parent_path().parent_path() == downloads, "in the folder asked for");
        Write(one->file(), "data");
        const char address[] = "https://example.com/secret";
        const bool attributes = !setxattr(one->file().c_str(), "user.xdg.origin.url", address, sizeof(address) - 1, 0);
        const auto kept = one->keep(downloads / "secret.tar.gz", false, error);
        Check(kept == downloads / "secret.tar.gz" && Read(kept) == "data", "the finished file has its name");
        char value[64];
        Check(!attributes || getxattr(kept.c_str(), "user.xdg.origin.url", value, sizeof(value)) < 0, "and not the address it came from");
    }
    Check(Count(downloads) == 1, "the folder goes with the download");

    {
        auto two = PrivateDownload::Create(downloads);
        Write(two->file(), "second");
        const auto kept = two->keep(downloads / "secret.tar.gz", false, error);
        Check(kept == downloads / "secret.tar (2).gz" && Read(downloads / "secret.tar.gz") == "data", "never over a file that is there");
        auto three = PrivateDownload::Create(downloads);
        Write(three->file(), "third");
        Check(three->keep(downloads / "secret.tar.gz", true, error) == downloads / "secret.tar.gz" && Read(downloads / "secret.tar.gz") == "third", "unless the user said so");
        auto four = PrivateDownload::Create(downloads);
        Write(four->file(), "fourth");
        error.clear();
        Check(four->keep(root / "missing" / "file", false, error).empty() && !error.empty(), "a folder that is gone is an error");
    }
    Check(Count(downloads) == 2, "a file that could not be kept is removed");

    Check(PrivateDownload::FolderFor(other / "file", downloads) == downloads, "on the same disk: where the next start looks");
    Check(PrivateDownload::FolderFor("/proc/file", downloads) == "/proc", "on another disk: beside the file");
    Check(!PrivateDownload::Create(root / "missing"), "no folder, no download there");

    // A complete file on its way to another disk (#985).
    {
        const fs::path stick = root / "Stick";
        fs::create_directories(stick / ".summit-private-00000000000000aa"); // of one that ended
        const std::string text(3 << 20, 'x');
        Write(other / "whole", text);
        std::atomic<bool> stop { false };
        error.clear();
        auto copy = PrivateDownload::Copy(other / "whole", stick, stop, error);
        Check(copy && error.empty() && Read(copy->file()) == text, "the file is copied");
        Check(Count(stick) == 1 && fs::exists(other / "whole"), "beside nothing left from before, and the first is still there");
        Write(stick / "name.bin", "mine");
        const auto kept = copy ? copy->keep(stick / "name.bin", false, error) : fs::path();
        copy.reset();
        Check(kept == stick / "name (2).bin" && Read(stick / "name.bin") == "mine" && Count(stick) == 2, "a file with its name stays");
        stop = true;
        Check(!PrivateDownload::Copy(other / "whole", stick, stop, error) && error.empty() && Count(stick) == 2, "stopped: no error, nothing left");
        stop = false;
        // As on a full disk.
        signal(SIGXFSZ, SIG_IGN);
        rlimit before { }, small { };
        getrlimit(RLIMIT_FSIZE, &before);
        small = { 1 << 20, before.rlim_max };
        setrlimit(RLIMIT_FSIZE, &small);
        Check(!PrivateDownload::Copy(other / "whole", stick, stop, error) && !error.empty() && Count(stick) == 2, "no room: an error, nothing left");
        setrlimit(RLIMIT_FSIZE, &before);
        error.clear();
        Check(!PrivateDownload::Copy(other / "whole", root / "missing", stop, error) && !error.empty(), "no folder: an error");
        fs::remove(other / "whole");
    }

    // Another Summit that runs keeps its own; once it is killed they go.
    int ready[2];
    Check(!pipe(ready), "a pipe");
    const pid_t child = fork();
    if (!child) {
        auto held = PrivateDownload::Create(downloads);
        Write(held->file(), "");
        Write(fs::path(held->file()) += ".wkdownload", "piece");
        [[maybe_unused]] auto written = write(ready[1], "x", 1);
        for (;;)
            pause();
    }
    char byte;
    Check(read(ready[0], &byte, 1) == 1, "the other one runs");
    auto mine = PrivateDownload::Create(downloads);
    Write(mine->file(), "");
    PrivateDownload::RemoveLeftovers(downloads);
    Check(Count(downloads) == 4, "a running download stays, another process's and our own");
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
    PrivateDownload::RemoveLeftovers(downloads);
    Check(Count(downloads) == 3 && fs::exists(mine->file()), "what a killed one left goes");
    mine.reset();

    // Nothing that is not Summit's.
    fs::create_directories(downloads / ".summit-private-0000000000000000");
    Write(downloads / ".summit-private-0000000000000000" / "mine.txt", "keep");
    Write(downloads / ".summit-private-file", "keep");
    fs::create_directory_symlink(other, downloads / ".summit-private-link");
    Write(other / "download", "keep");
    PrivateDownload::RemoveLeftovers(downloads);
    Check(Count(downloads) == 5 && fs::exists(downloads / ".summit-private-0000000000000000" / "mine.txt") && fs::exists(other / "download"), "files of the user's stay");
    PrivateDownload::RemoveLeftovers(root / "missing");

    fs::remove_all(root);
    if (!gFailures)
        std::puts("private download tests passed");
    return gFailures ? 1 : 0;
}
