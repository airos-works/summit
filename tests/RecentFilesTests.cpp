// The desktop's list of recent files without some of them (linux/common/RecentFiles).
#include "common/RecentFiles.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

using summit::desktop::RecentFiles;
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

std::string Read(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

const std::string kHead = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<xbel version=\"1.0\"\n      xmlns:bookmark=\"http://www.freedesktop.org/standards/desktop-bookmarks\"\n>\n";
const std::string kOne = "  <bookmark href=\"file:///home/a/one.pdf\" added=\"2026-12-24T13:23:37Z\">\n    <info>\n      <metadata owner=\"http://freedesktop.org\">\n"
                         "        <bookmark:applications>\n          <bookmark:application name=\"Summit\" count=\"1\"/>\n        </bookmark:applications>\n      </metadata>\n    </info>\n  </bookmark>\n";
const std::string kTwo = "  <bookmark href=\"file:///home/a/A%20%26%20B/r%C3%A9sum%C3%A9&apos;s.txt\"/>\n";
const std::string kThree = "  <bookmark added=\"x\" href='file://host/home/a/Tom &amp; Co'><title>one.pdf</title></bookmark>\n";
const std::string kWeb = "  <bookmark href=\"https://example.com/home/a/one.pdf\"></bookmark>\n";
const std::string kEnd = "</xbel>";

} // namespace

int main()
{
    const auto all = kHead + kOne + kTwo + kThree + kWeb + kEnd;
    const std::string two = "/home/a/A & B/résumé's.txt", three = "/home/a/Tom & Co";
    Check(RecentFiles::Paths(all) == std::set<std::string> { "/home/a/one.pdf", two, three }, "the files in the list");
    Check(RecentFiles::Without(all, { "/home/a/one.pdf" }) == kHead + kTwo + kThree + kWeb + kEnd, "that entry alone goes");
    Check(RecentFiles::Without(all, { two }) == kHead + kOne + kThree + kWeb + kEnd, "a name with spaces, marks and accents");
    Check(RecentFiles::Without(all, { three, "/home/a/one.pdf" }) == kHead + kTwo + kWeb + kEnd, "two of them");
    Check(RecentFiles::Without(all, { "/home/a", "/home/a/one", "one.pdf", "" }) == all, "nothing else, byte for byte");
    Check(RecentFiles::Without("", { "/x" }).empty() && RecentFiles::Paths("no list").empty(), "no list");
    // Broken lists stay as they are.
    for (const std::string broken : { "<bookmark href=\"file:///home/a/one.pdf\"", "<bookmark href=\"file:///home/a/one.pdf\">", "<bookmark href=\"file:///home/a/one.pdf>\n<bookmark " })
        Check(RecentFiles::Without(broken, { "/home/a/one.pdf" }) == broken, "a list that breaks off");

    char folder[] = "/tmp/summit-recent-XXXXXX";
    const fs::path root = mkdtemp(folder);
    const auto file = root / "real.xbel", link = root / "recently-used.xbel";
    std::ofstream(file) << all;
    chmod(file.c_str(), 0600);
    fs::create_symlink(file, link);
    Check(RecentFiles::Remove(link, { "/home/a/one.pdf" }) && Read(file) == kHead + kTwo + kThree + kWeb + kEnd, "in the file");
    struct stat info;
    Check(fs::is_symlink(link) && !stat(file.c_str(), &info) && (info.st_mode & 0777) == 0600, "a link stays one, and the file's rights");
    const auto before = fs::last_write_time(file);
    Check(RecentFiles::Remove(link, { "/home/a/one.pdf" }) && fs::last_write_time(file) == before, "not written without a reason");
    Check(RecentFiles::Remove(root / "none.xbel", { "/x" }) && !fs::exists(root / "none.xbel"), "no list: none is made");
    fs::remove(link);
    fs::create_symlink("/dev/null", link);
    Check(RecentFiles::Remove(link, { "/x" }) && fs::is_symlink(link), "a person who keeps none");
    Check(std::distance(fs::directory_iterator(root), fs::directory_iterator()) == 2, "nothing else is left");
    fs::remove_all(root);
    if (!gFailures)
        std::puts("recent files tests passed");
    return gFailures ? 1 : 0;
}
