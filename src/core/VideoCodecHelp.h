#pragma once
// Videos that this computer has no decoder for (docs/linux.md, "Video codecs"):
// what is missing, how the system's packages add it, and a message on the
// video itself. For Linux, where codecs come from the distribution; the other
// platforms have their own.
//
// How a front end uses it:
//  1. Find out which decoders there are (Codecs) and which system this is
//     (SystemOf). While Missing(), put PageScript() into every view's user
//     content, in the isolated world kWorldName with the handler kHandlerName,
//     at document start in all frames. Evaluate kStopScript in that world and
//     put it in again when the state changes.
//  2. Its messages are the person's clicks: ParseMessage().
//  3. InstallerFor() is the command that adds what the system's own
//     repositories have, run by pkexec: the system asks for the password.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace summit::videocodecs {

inline constexpr const char* kWorldName = "summit-video-help";
inline constexpr const char* kHandlerName = "summitVideoHelp";
extern const char* const kStopScript;

// The formats of which some systems have no decoder. MPEG-4 (Part 2, as old
// DivX files) stands for what FFmpeg plays and nothing else here does.
struct Codecs {
    bool h264 = true, hevc = true, mpeg4 = true;
    bool operator==(const Codecs&) const = default;
};
inline bool Missing(const Codecs& codecs) { return !codecs.h264 || !codecs.hevc || !codecs.mpeg4; }
// One line, for the helper process that looks.
std::string ToLine(const Codecs&);
std::optional<Codecs> FromLine(std::string_view);

enum class System {
    Fedora,
    FedoraImage,    // Silverblue, Kinoite: /usr is read-only
    Debian,
    Ubuntu,         // and what is made from it
    AppImage,       // plays with the codecs inside it
    Other,
};
// From /etc/os-release. ostree: /run/ostree-booted is there.
System SystemOf(std::string_view osRelease, bool ostree, bool appImage);
// The website's page, at the part about this system.
std::string HelpPage(System);

struct Installer {
    std::vector<std::string> command;   // for pkexec, with absolute paths
    std::string terminal;               // the same to type
    Codecs adds { false, false, false };
};
// Nothing when the system's repositories have none of what is missing.
std::optional<Installer> InstallerFor(System, const Codecs&);

enum class Phase { Idle, Installing, Restart };
// What Preferences say.
std::string StatusText(System, const Codecs&, Phase);

std::string PageScript(System, const Codecs&, Phase);
enum class Action { Install, Help };
std::optional<Action> ParseMessage(std::string_view json);

} // namespace summit::videocodecs
