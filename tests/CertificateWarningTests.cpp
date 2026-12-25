#include "core/CertificateWarning.h"

#include <cstdio>
#include <cstdlib>

using namespace summit;
using namespace summit::certificateproblem;
using Window = CertificateFailure::Window;

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

static CertificateFailure Router()
{
    CertificateFailure failure;
    failure.host = "router.example";
    failure.problems = UnknownIssuer;
    failure.sha256 = "aa";
    failure.forbidden = false;
    return failure;
}

static bool Says(const CertificateWarning& warning, const std::string& text)
{
    for (const auto& one : warning.paragraphs) if (one.find(text) != std::string::npos) return true;
    return false;
}

int main()
{
    auto offered = WarnOfCertificate(Router());
    CHECK(offered.offered && !offered.passes && !offered.changed && offered.button == "Continue to router.example");
    CHECK(Says(offered, "not signed by an authority Summit trusts") && Says(offered, "for a week"));

    // Where there is no way on, and nothing that was accepted opens one.
    auto none = [](CertificateFailure failure) {
        failure.accepted = { failure.sha256.empty() ? "aa" : failure.sha256 };
        const auto warning = WarnOfCertificate(failure);
        return !warning.offered && !warning.passes && warning.button.empty() && !warning.title.empty() && !warning.paragraphs.empty();
    };
    auto failure = Router();
    failure.forbidden = true;
    CHECK(none(failure) && Says(WarnOfCertificate(failure), "allows only verified connections"));
    failure.forbidden = std::nullopt;
    CHECK(none(failure) && !Says(WarnOfCertificate(failure), "allows only verified connections"));
    // What a page embeds offers nothing, but the pictures of an accepted router load.
    failure = Router(); failure.page = false;
    CHECK(!WarnOfCertificate(failure).offered && !WarnOfCertificate(failure).passes);
    failure.accepted = { "bb" }; CHECK(!WarnOfCertificate(failure).offered && !WarnOfCertificate(failure).passes);
    failure.accepted = { "aa" }; CHECK(WarnOfCertificate(failure).passes);
    failure.forbidden = true; CHECK(none(failure));
    failure = Router(); failure.sha256.clear(); CHECK(none(failure));
    failure = Router(); failure.host.clear(); CHECK(none(failure));
    failure = Router(); failure.problems |= Revoked; CHECK(none(failure) && Says(WarnOfCertificate(failure), "revoked"));
    failure = Router(); failure.problems = DistrustedIssuer; CHECK(none(failure) && Says(WarnOfCertificate(failure), "issuer"));

    // Exactly the certificate that was accepted passes.
    failure = Router(); failure.accepted = { "bb", "aa" };
    CHECK(WarnOfCertificate(failure).passes && !WarnOfCertificate(failure).offered);
    failure.accepted = { "bb" };
    const auto changed = WarnOfCertificate(failure);
    CHECK(!changed.passes && changed.offered && changed.changed && changed.title == "The identity of router.example has changed");

    failure = Router(); failure.window = Window::Private;
    CHECK(Says(WarnOfCertificate(failure), "until the private windows close") && !Says(WarnOfCertificate(failure), "week"));
    failure.window = Window::Tor;
    CHECK(Says(WarnOfCertificate(failure), "until the Tor windows close"));

    CHECK(CertificateProblemText(0).empty());
    CHECK(CertificateProblemText(OtherSite | Expired) == "it is for another site and it has expired");
    CHECK(CertificateProblemText(UnknownIssuer | OtherSite | Expired).find("trusts, it is for another site and it") != std::string::npos);
    std::puts("certificate warning: ok");
}
