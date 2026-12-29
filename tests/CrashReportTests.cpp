#include "core/CrashReport.h"

#include <chrono>
#include <fstream>
#include <iostream>

using namespace summit::crash;
namespace fs = std::filesystem;

static int failures = 0;
static void Expect(bool right, const std::string& what)
{
    if (right) return;
    ++failures;
    std::cerr << "FAIL " << what << "\n";
}

static const std::string kNote = "summit-crash 1\nsignal 11\naddress 10\nframe 7f0000001234\nframe 7f0000501000\nframe 5000\nframe 7ffc00000010\nframe zz\n"
    "map 7f0000000000-7f0000001000 r--p 00000000 08:01 12 /opt/summit/lib/libWPEWebKit-2.0.so.1.12.1\n"
    "map 7f0000001000-7f0000400000 r-xp 00001000 08:01 12 /opt/summit/lib/libWPEWebKit-2.0.so.1.12.1\n"
    "map 7f0000500000-7f0000600000 r-xp 00000000 08:01 13 /home/someone/My Secret/lib one.so (deleted)\n"
    "map 7f0000700000-7f0000800000 r--s 00000000 08:01 14 /home/someone/Diary.pdf\n"
    "map 7ffc00000000-7ffc00100000 rwxp 00000000 00:00 0 [stack]\nend\n";

int main()
{
    const auto report = Parse(kNote);
    Expect(report && report->signal == 11 && report->frames.size() == 4, "a whole note");
    if (!report) return 1;
    Expect(report->frames[0] == "libWPEWebKit-2.0.so.1.12.1+0x1234", "a frame by its distance from the file's beginning: " + report->frames[0]);
    Expect(report->frames[1] == "lib?one.so+0x1000", "a replaced file: " + report->frames[1]);
    Expect(report->frames[2] == "(no file)" && report->frames[3] == "(no file)", "code in no file");
    const About about { "0.1.0", "Linux x86_64, GNOME" };
    const auto text = Text(*report, about);
    for (const char* private_ : { "someone", "Secret", "Diary", "/opt", "/home", "7ffc" }) Expect(text.find(private_) == std::string::npos && IssueURL(*report, about).find(private_) == std::string::npos, std::string("not in the report: ") + private_);
    Expect(text.find("SIGSEGV (bad memory access)") != std::string::npos && text.find("Summit 0.1.0\nLinux x86_64, GNOME\n") == 0, "the report's text");
    Expect(IssueURL(*report, about).find("title=Crash%3A%20SIGSEGV%20in%20libWPEWebKit") != std::string::npos, "the form's title: " + IssueURL(*report, about));
    auto page = *report;
    page.page = true;
    Expect(Text(page, about).find("\nA page's process\nSIGSEGV") != std::string::npos && IssueURL(page, about).find("title=Page%20crash%3A%20SIGSEGV") != std::string::npos, "a page's process");
    Expect(Parse("summit-crash 1\nsignal 11\nframe 1\nend\nframe 2\n")->frames.size() == 2, "callers after the end, which a page's process adds when it can");
    Expect(!Parse(kNote.substr(0, kNote.size() - 4)), "a note that was cut short");
    Expect(!Parse("") && !Parse("end\n") && !Parse("summit-crash 2\nsignal 11\nend\n") && !Parse("summit-crash 1\nend\n"), "not a note");
    Report deep { "", 11, 0, "", std::vector<std::string>(64, std::string(90, 'x') + "+0x123456") };
    Expect(IssueURL(deep, about).size() <= 6000 && IssueURL(deep, about).find("more") != std::string::npos, "a deep stack fits the form");
    Expect(Fault({ "", 0, 0xc0000005, { } }) == "Exception 0xc0000005 (bad memory access)", "Windows");
    Expect(Text(*Parse("summit-crash 1\nversion 0.0.9, WebKit 2.51.1\nsignal 6\nend\n"), about).starts_with("Summit 0.0.9, WebKit 2.51.1\n"), "the crashed run's own version, not today's");
    std::string many = "summit-crash 1\nsignal 6\n";
    for (int i = 0; i < 500; ++i) many += "frame 1000\n";
    Expect(Parse(many + "end\n")->frames.size() == 64, "no more frames than a reader needs");

    const auto folder = fs::temp_directory_path() / ("summit-crash-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Expect(!Take(folder), "no folder");
    fs::create_directories(folder);
    const auto write = [&](const char* name, const std::string& text, int age) {
        std::ofstream(folder / name, std::ios::binary) << text;
        fs::last_write_time(folder / name, fs::file_time_type::clock::now() - std::chrono::hours(age));
    };
    write("crash-1.note", "summit-crash 1\nsignal 6\nend\n", 5);
    write("crash-2.note", kNote, 1);
    write("other.txt", "x", 0);
    const auto taken = Take(folder);
    Expect(taken && taken->signal == 11, "the newest one");
    Expect(!Take(folder) && fs::exists(folder / "other.txt") && !fs::exists(folder / "crash-1.note"), "asked about once; other files stay");
    write("crash-3.note", "summit-crash 1\nsignal 6\n", 0);
    Expect(!Take(folder) && !fs::exists(folder / "crash-3.note"), "one cut short goes too");
    fs::remove_all(folder);
    Report thrown;
    thrown.exception = "java.lang.IllegalStateException";
    thrown.frames = { "android.os.Handler.post(Handler.java:1)", "works.airos.summit.browser.Browser.show(Browser.kt:7)" };
    Expect(Fault(thrown) == "Exception java.lang.IllegalStateException", "an exception's class");
    Expect(IssueURL(thrown, { "1", "Android 16" }).find("IllegalStateException%20in%20works.airos.summit") != std::string::npos, "filed under Summit's own code");
    if (!failures) std::cout << "crash report: all right\n";
    return failures ? 1 : 0;
}
