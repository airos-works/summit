// What goes of the compiled scripts on disk (linux/common/ScriptCache, #1074).
#include "common/ScriptCache.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <utime.h>

using namespace summit::desktop::scriptcache;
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
fs::path gRoot;
fs::path File(const char* path, time_t age = 0)
{
    const auto file = gRoot / path;
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "x";
    const utimbuf times { std::time(nullptr) - age, std::time(nullptr) - age };
    utime(file.c_str(), &times);
    return file;
}
// The profile, container 3, and an older engine's folder.
struct Files {
    fs::path a = File("e1/a.example-1/one.script", 7200), a2 = File("e1/a.example-1/two.script"), b = File("e1/b-c.example-1/one.script"),
             contained = File("e1/a.example-1000000000003/one.script"), older = File("e0/a.example-1/one.script", 7200), foreign = File("e1/notes/one.script");
};
} // namespace

int main()
{
    char name[] = "/tmp/summit-script-cache-XXXXXX";
    if (!mkdtemp(name))
        return 1;
    gRoot = name;

    Check(OwnerOf("a.example-1") && OwnerOf("a.example-1")->site == "a.example" && !OwnerOf("a.example-1")->container, "the profile's folder");
    Check(OwnerOf("b-c.example-1000000000003") && OwnerOf("b-c.example-1000000000003")->site == "b-c.example"
        && OwnerOf("b-c.example-1000000000003")->container == 3, "a container's folder");
    Check(!OwnerOf("a.example") && !OwnerOf("-1") && !OwnerOf("a.example-") && !OwnerOf("a.example-xyz"), "other names");

    {
        Files files;
        RemoveIn(gRoot, { 0, { "a.example" }, { }, 0 });
        Check(!fs::exists(files.a.parent_path()) && !fs::exists(files.older), "a site goes, from every engine's folder");
        Check(fs::exists(files.b) && fs::exists(files.contained) && fs::exists(files.foreign), "other sites and containers stay");
    }
    {
        Files files;
        RemoveIn(gRoot, { 3, { }, { }, 0 });
        Check(!fs::exists(files.contained) && fs::exists(files.a) && fs::exists(files.b), "a container's alone");
    }
    {
        Files files;
        const auto apart = File("e1/1000000000003/SITE/one.script"), other = File("e1/1000000000004/SITE/one.script"), own = File("e1/1/SITE/one.script");
        RemoveContainersIn(gRoot, [](uint32_t container) { return container != 4; });
        Check(!fs::exists(files.contained) && !fs::exists(apart), "those of containers that are gone");
        Check(fs::exists(other) && fs::exists(own) && fs::exists(files.a) && fs::exists(files.b) && fs::exists(files.foreign), "others stay");
        fs::remove_all(gRoot / "e1" / "1000000000004");
        fs::remove_all(gRoot / "e1" / "1");
    }
    {
        Files files;
        RemoveIn(gRoot, { 0, { }, { "a.example" }, 0 });
        Check(fs::exists(files.a) && !fs::exists(files.b) && fs::exists(files.contained), "all but the kept sites");
    }
    {
        Files files;
        RemoveIn(gRoot, { 0, { }, { }, std::time(nullptr) - 3600 });
        Check(fs::exists(files.a) && !fs::exists(files.a2) && !fs::exists(files.b) && fs::exists(files.older), "those of the last hour");
    }
    {
        Files files;
        RemoveIn(gRoot, { });
        Check(!fs::exists(files.a) && !fs::exists(files.b) && !fs::exists(files.older) && fs::exists(files.contained), "all of the profile's");
        RemoveIn(gRoot / "missing", { });
    }
    // The same with the names that say no site.
    fs::remove_all(gRoot);
    fs::create_directories(gRoot);
    const std::string salt("\x01\x00\xffsalt!", 8), a = SiteFolder(salt, "a.example"), b = SiteFolder(salt, "b-c.example");
    // printf '\x01\x00\xffsalt!a.example' | sha1sum
    Check(a == "C4BB8AC90726609C76D3829EA2FB2FEB97C8436E", "a site's folder is named as the engine names it");
    const auto hashed = [&] {
        std::ofstream(gRoot / "salt", std::ios::binary) << salt;
        return Files { File(("e1/1/" + a + "/one.script").c_str(), 7200), File(("e1/1/" + a + "/two.script").c_str()), File(("e1/1/" + b + "/one.script").c_str()),
            File(("e1/1000000000003/" + a + "/one.script").c_str()), File(("e0/1/" + a + "/one.script").c_str(), 7200), File("e1/notes/one.script") };
    };
    {
        const auto files = hashed();
        RemoveIn(gRoot, { 0, { "a.example" }, { }, 0 });
        Check(!fs::exists(files.a.parent_path()) && !fs::exists(files.older) && fs::exists(files.b) && fs::exists(files.contained) && fs::exists(files.foreign), "hashed: a site");
    }
    {
        const auto files = hashed();
        RemoveIn(gRoot, { 3, { }, { }, 0 });
        Check(!fs::exists(files.contained) && fs::exists(files.a) && fs::exists(files.b), "hashed: a container's alone");
    }
    {
        const auto files = hashed();
        RemoveIn(gRoot, { 0, { }, { "a.example" }, 0 });
        Check(fs::exists(files.a) && !fs::exists(files.b) && fs::exists(files.contained), "hashed: all but the kept sites");
    }
    {
        const auto files = hashed();
        RemoveIn(gRoot, { 0, { }, { }, std::time(nullptr) - 3600 });
        Check(fs::exists(files.a) && !fs::exists(files.a2) && !fs::exists(files.b.parent_path()) && fs::exists(files.older) && fs::exists(files.contained),
            "hashed: those of the last hour, and no empty folder stays");
    }
    {
        const auto files = hashed();
        fs::remove(gRoot / "salt");
        RemoveIn(gRoot, { 0, { "a.example" }, { }, 0 });
        Check(fs::exists(files.a), "hashed: without the salt no site is found");
        RemoveIn(gRoot, { 0, { }, { "a.example" }, 0 });
        Check(!fs::exists(files.a), "and none is kept");
    }
    {
        unsetenv("SUMMIT_BYTECODE_CACHE");
        Start(gRoot);
        const char* folder = std::getenv("WEBKIT_HAIKU_BYTECODE_CACHE");
        Check(folder && folder == (gRoot / "compiled-scripts").string(), "the default gives the engine a folder");
        const auto file = File("compiled-scripts/e1/a.example-1/one.script");
        Remove({ 0, { "a.example" }, { }, 0 });
        Check(!fs::exists(file), "Remove() works in that folder");
        File("compiled-scripts/e1/a.example-1/one.script");
        const auto other = File("compiled-scripts/e1/b.example-1/one.script");
        Seal();
        Seal();
        std::error_code error;
        Check(fs::is_regular_file(gRoot / "compiled-scripts") && !fs::create_directories(gRoot / "compiled-scripts/e1/c.example-1", error) && error,
            "nothing can be written after Seal()");
        Remove({ 0, { "a.example" }, { }, 0 });
        Start(gRoot);
        Check(!fs::exists(file) && fs::exists(other) && !fs::exists(gRoot / "compiled-scripts.sealed"), "what was removed then is gone at the next start, the rest is back");
        Seal();
        Remove({ });
        fs::remove(gRoot / "compiled-scripts");
        Start(gRoot);
        Check(!fs::exists(other), "also when the run ended between the two steps");
        File("compiled-scripts/e1/a.example-1/one.script");
        setenv("SUMMIT_BYTECODE_CACHE", "0", 1);
        Start(gRoot);
        Check(!std::getenv("WEBKIT_HAIKU_BYTECODE_CACHE") && !fs::exists(gRoot / "compiled-scripts"), "off: no folder, and what was there goes");
        setenv("SUMMIT_BYTECODE_CACHE", "1", 1);
        Start(gRoot);
        Check(std::getenv("WEBKIT_HAIKU_BYTECODE_CACHE"), "can explicitly enable caching again");
        unsetenv("SUMMIT_BYTECODE_CACHE");
    }
    fs::remove_all(gRoot);
    if (!gFailures)
        std::puts("script cache tests passed");
    return gFailures ? 1 : 0;
}
