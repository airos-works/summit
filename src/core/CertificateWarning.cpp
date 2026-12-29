#include "CertificateWarning.h"

#include "Profile.h"

#include <algorithm>

namespace summit {
namespace {
std::string Lifetime(CertificateFailure::Window window)
{
    if (window == CertificateFailure::Window::Tor) return "until the Tor windows close";
    if (window == CertificateFailure::Window::Private) return "until the private windows close";
    constexpr auto days = kTrustedCertificateLifetime / (24 * 3600);
    return days == 7 ? "for a week" : "for " + std::to_string(days) + (days == 1 ? " day" : " days");
}
}

std::string CertificateProblemText(unsigned problems)
{
    using namespace certificateproblem;
    static constexpr struct { unsigned problem; const char* text; } texts[] {
        { UnknownIssuer, "it is not signed by an authority Summit trusts" }, { OtherSite, "it is for another site" },
        { NotYetValid, "it is not valid yet" }, { Expired, "it has expired" }, { Revoked, "it has been revoked" },
        { DistrustedIssuer, "its issuer is no longer trusted" }, { Insecure, "it uses an insecure algorithm" },
        { NotLogged, "it was not publicly logged as browsers require (Certificate Transparency)" } };
    std::vector<std::string> found;
    for (const auto& one : texts) if (problems & one.problem) found.push_back(one.text);
    std::string text;
    for (size_t i = 0; i < found.size(); ++i) text += (i ? (i + 1 == found.size() ? " and " : ", ") : "") + found[i];
    return text;
}

CertificateWarning WarnOfCertificate(const CertificateFailure& failure)
{
    using namespace certificateproblem;
    CertificateWarning warning;
    const auto& host = failure.host;
    // Final, also for a certificate that was accepted before for another reason.
    if (failure.problems & (Revoked | DistrustedIssuer)) {
        warning.title = "Summit stopped the connection";
        warning.paragraphs = { failure.problems & Revoked ? "The website's certificate has been revoked."
            : "The issuer is no longer trusted for this certificate." };
        return warning;
    }
    const auto problem = CertificateProblemText(failure.problems);
    const auto who = "Summit could not verify the certificate of " + host + (problem.empty() ? "." : ": " + problem + ".")
        + " Someone could be impersonating " + host + " to read what you send it.";
    warning.title = "This connection is not private";
    warning.paragraphs = { who };
    if (host.empty() || failure.sha256.empty() || failure.forbidden != false) {
        if (host.empty()) warning.paragraphs = { "Summit could not verify the website's certificate." };
        else if (failure.forbidden == true) warning.paragraphs.push_back(host + " allows only verified connections, so there is no way to go on.");
        return warning;
    }
    if (std::ranges::find(failure.accepted, failure.sha256) != failure.accepted.end()) {
        warning.passes = true;
        return warning;
    }
    if (!failure.page) return warning;
    warning.offered = true;
    warning.button = "Continue to " + host;
    warning.changed = !failure.accepted.empty();
    if (warning.changed) {
        // More than a certificate Summit cannot check.
        warning.title = "The identity of " + host + " has changed";
        warning.paragraphs = { "You accepted a different certificate for " + host + " before. The device may have been reset or given a new "
                               "certificate, or someone may be impersonating it to read what you send it.",
            "Continue only if you know why the certificate changed." };
    } else
        warning.paragraphs.push_back("Continue only if you know this device or site, such as your own router, and trust the network you are on. "
            "Summit will then remember this certificate for " + host + " " + Lifetime(failure.window)
            + ", and not ask again unless the certificate changes.");
    return warning;
}

}
