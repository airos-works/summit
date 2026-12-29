#pragma once
// A website whose certificate could not be verified (#938): what the page in
// its place says, and whether the person may go on. A router, a network drive
// or another device at home often has a certificate that no authority signed.
//
// An exception counts for one host, whatever the port, and exactly the
// certificate that was shown. An ordinary window's lasts
// kTrustedCertificateLifetime (Profile::trustedCertificates) and can be taken
// back in Preferences; those of private and of Tor windows are in memory only,
// each apart, and end with the windows.
//
// There is never a way on where the site forbids it (HSTS), for a certificate
// that was revoked or whose issuer is distrusted. A frame and anything else
// that a page embeds never offers one; there, only a certificate passes that
// was accepted for the same host before. A front end that cannot tell whether
// the site forbids it offers none either.

#include <optional>
#include <string>
#include <vector>

namespace summit {

// What is wrong with a certificate; several can be true at once.
namespace certificateproblem {
constexpr unsigned UnknownIssuer = 1, OtherSite = 2, NotYetValid = 4, Expired = 8, Insecure = 16,
    NotLogged = 32, // Certificate Transparency (#408)
    Revoked = 64, DistrustedIssuer = 128;
}

struct CertificateFailure {
    enum class Window { Ordinary, Private, Tor };
    std::string host;
    unsigned problems = 0;
    // Lower-case hex SHA-256 of the site's own certificate (DER); empty: unknown.
    std::string sha256;
    // Whether the site forbids a way past (HSTS); nothing: not known.
    std::optional<bool> forbidden;
    // The page itself, not a frame in it or something it embeds.
    bool page = true;
    Window window = Window::Ordinary;
    // The certificates that were accepted for the host before, as sha256: the
    // window's own (private and Tor windows' from memory), and in a private
    // window the ordinary windows' too. A Tor window gets none of those.
    std::vector<std::string> accepted;
};

struct CertificateWarning {
    // The certificate was accepted before: load the page with it, no warning.
    bool passes = false;
    // The page has a button to go on.
    bool offered = false;
    // Another certificate was accepted for the host before.
    bool changed = false;
    std::string title;
    std::vector<std::string> paragraphs;
    // The button's text, where there is one.
    std::string button;
};

CertificateWarning WarnOfCertificate(const CertificateFailure&);
// "it has expired and it is for another site"; empty for no known problem.
std::string CertificateProblemText(unsigned problems);

}
