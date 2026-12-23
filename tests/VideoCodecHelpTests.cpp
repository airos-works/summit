// Missing video codecs on Linux: which system this is, what its packages add,
// and what is said. The page script runs in tools/test-video-codec-help.mjs.
#include "core/VideoCodecHelp.h"
#include <cstdio>
#include <string>
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)

using namespace summit::videocodecs;

int main()
{
    auto system = [](const char* text, bool ostree = false, bool appImage = false) { return SystemOf(text, ostree, appImage); };
    const char* const fedora = "NAME=\"Fedora Linux\"\nVERSION_ID=45\nID=fedora\nPLATFORM_ID=\"platform:f45\"\n";
    CHECK(system(fedora) == System::Fedora && system(fedora, true) == System::FedoraImage && system(fedora, false, true) == System::AppImage);
    CHECK(system("ID=nobara\nID_LIKE=\"fedora\"\n") == System::Fedora);
    CHECK(system("ID=\"rocky\"\nID_LIKE=\"rhel centos fedora\"\n") == System::Other && system("ID=\"centos\"\nID_LIKE=\"rhel fedora\"") == System::Other);
    CHECK(system("PRETTY_NAME=\"Debian GNU/Linux 13 (trixie)\"\nVERSION_ID=\"13\"\nID=debian") == System::Debian);
    CHECK(system("ID=ubuntu\nID_LIKE=debian\n") == System::Ubuntu && system("ID=linuxmint\r\nID_LIKE=\"ubuntu debian\"\r\n") == System::Ubuntu);
    CHECK(system("ID=arch\n") == System::Other && system("") == System::Other && system("VARIANT_ID=fedora\nID") == System::Other);
    CHECK(system("ID=endless\nID_LIKE=\"debian\"\n", true) == System::Other);   // apt installs nothing there

    const Codecs all, none { false, false, false }, stub { false, false, true }, plain { true, false, true };
    CHECK(!Missing(all) && Missing(none) && Missing(stub) && Missing(plain));
    for (const auto& codecs : { all, none, stub, plain }) CHECK(FromLine(ToLine(codecs)) == codecs);
    CHECK(FromLine("(process:12): warning\nvideo-codecs h264=1 hevc=0 mpeg4=1\nmore") == plain);
    CHECK(!FromLine("") && !FromLine("video-codecs h264=1") && !FromLine("video-codecs h264=1 hevc=0 mpeg4=2"));

    // Fedora has H.264 from Cisco and no HEVC.
    const auto dnf = InstallerFor(System::Fedora, none);
    CHECK(dnf && dnf->command.front() == "/usr/bin/dnf" && dnf->command.size() == 6 && dnf->adds == (Codecs { true, false, true }));
    CHECK(InstallerFor(System::Fedora, stub)->adds == (Codecs { true, false, false }));
    CHECK(!InstallerFor(System::Fedora, plain) && !InstallerFor(System::Fedora, all));
    for (const auto debian : { System::Debian, System::Ubuntu }) {
        const auto apt = InstallerFor(debian, none);
        CHECK(apt && apt->command.size() == 3 && apt->command[2].find("install gstreamer1.0-libav") != std::string::npos && apt->adds == (Codecs { true, true, true }));
        CHECK(InstallerFor(debian, plain)->adds == (Codecs { false, true, false }) && !InstallerFor(debian, all));
    }
    for (const auto other : { System::FedoraImage, System::AppImage, System::Other }) CHECK(!InstallerFor(other, none));

    CHECK(HelpPage(System::Fedora) == "https://summitbrowser.works/linux-codecs/#fedora" && HelpPage(System::Other) == "https://summitbrowser.works/linux-codecs/");
    CHECK(StatusText(System::Fedora, stub, Phase::Idle).starts_with("H.264 and HEVC are missing"));
    CHECK(StatusText(System::Fedora, plain, Phase::Idle).find("Fedora") != std::string::npos && StatusText(System::Other, plain, Phase::Idle).find("Fedora") == std::string::npos);
    CHECK(StatusText(System::Debian, stub, Phase::Restart).find("open it again") != std::string::npos);

    const auto script = PageScript(System::Fedora, stub, Phase::Installing);
    CHECK(script.starts_with("((options) =>") && script.ends_with(");") && script.find("\"phase\":\"installing\"") != std::string::npos
        && script.find("\"adds\":{\"h264\":true,\"hevc\":false,\"mpeg4\":false}") != std::string::npos);
    CHECK(script.size() < 16000);   // one string literal: MSVC's limit

    CHECK(ParseMessage(R"({"action":"install"})") == Action::Install && ParseMessage(R"({"action":"help"})") == Action::Help);
    for (const char* text : { "", "install", "[]", "{}", R"({"action":1})", R"({"action":"installer"})", "{\"action\":" }) CHECK(!ParseMessage(text));
    CHECK(!ParseMessage("{\"action\":\"help\",\"x\":\"" + std::string(300, 'x') + "\"}"));
    if (!failures) std::puts("video codec help: ok");
    return failures != 0;
}
