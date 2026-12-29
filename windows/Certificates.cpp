// A page whose certificate could not be verified (#938): the page that says so
// and, where src/core/CertificateWarning.h allows it, the way on to the site.
// docs/windows.md.
#include <winsock2.h>
#include <ws2tcpip.h>
#include "Certificates.h"
#include "OffTheRecord.h"
#include "Menu.h"
#include "core/Address.h"
#include <ctime>
#include <wincrypt.h>
#include <WebKit/WKArray.h>
#include <WebKit/WKAuthenticationChallenge.h>
#include <WebKit/WKAuthenticationDecisionListener.h>
#include <WebKit/WKCredential.h>
#include <WebKit/WKData.h>
#include <WebKit/WKPage.h>
#include <WebKit/WKProtectionSpace.h>
#include <WebKit/WKProtectionSpaceCurl.h>

extern "C" __declspec(dllimport) WKArrayRef WKSummitCopyCertificateChain(WKPageRef);

namespace summit::win {
namespace {
constexpr auto kContinue = "certificate-continue", kShow = "certificate-show";

// As an address has it.
std::string hostOf(std::string host)
{
    std::ranges::transform(host, host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return host.find(':') != host.npos && !host.starts_with('[') ? "[" + host + "]" : host;
}

int portOf(const std::string& url)
{
    auto place = url.substr(std::min(url.size(), url.find("://") + 3));
    place = place.substr(0, place.find_first_of("/?#"));
    const auto colon = place.rfind(':');
    const auto port = colon != place.npos && place.find(']', colon) == place.npos ? std::atoi(place.c_str() + colon + 1) : 0;
    return port ? port : url.starts_with("https:") ? 443 : 80;
}

CertificateFailure::Window kindOf(const Tab& tab)
{
    return tab.window.tor ? CertificateFailure::Window::Tor : tab.apart() ? CertificateFailure::Window::Private : CertificateFailure::Window::Ordinary;
}

// The certificate names the host: "*" stands for one label.
bool names(const CERT_INFO& info, const std::string& host)
{
    const auto* extension = CertFindExtension(szOID_SUBJECT_ALT_NAME2, info.cExtension, info.rgExtension);
    CERT_ALT_NAME_INFO* list = nullptr;
    DWORD size = 0;
    if (!extension || !CryptDecodeObjectEx(X509_ASN_ENCODING, szOID_SUBJECT_ALT_NAME2, extension->Value.pbData, extension->Value.cbData,
            CRYPT_DECODE_ALLOC_FLAG, nullptr, &list, &size)) return false;
    const auto bare = host.starts_with('[') ? host.substr(1, host.size() - 2) : host;
    BYTE address[16];
    const DWORD length = InetPtonA(AF_INET, bare.c_str(), address) == 1 ? 4 : InetPtonA(AF_INET6, bare.c_str(), address) == 1 ? 16 : 0;
    bool found = false;
    for (DWORD i = 0; i < list->cAltEntry && !found; ++i) {
        const auto& entry = list->rgAltEntry[i];
        if (length) {
            found = entry.dwAltNameChoice == CERT_ALT_NAME_IP_ADDRESS && entry.IPAddress.cbData == length
                && !memcmp(entry.IPAddress.pbData, address, length);
        } else if (entry.dwAltNameChoice == CERT_ALT_NAME_DNS_NAME) {
            const auto name = hostOf(utf8(entry.pwszDNSName));
            const auto dot = host.find('.');
            found = name == host || (name.starts_with("*.") && dot && dot != host.npos && name.substr(1) == host.substr(dot));
        }
    }
    LocalFree(list);
    return found;
}

// verified: OpenSSL's result (X509_V_ERR_…), which names one problem only; 0
// where the check failed after it.
unsigned problemsOf(int verified, const CERT_CONTEXT* certificate, const std::string& host)
{
    using namespace certificateproblem;
    unsigned problems = 0;
    switch (verified) {
    case 2: case 18: case 19: case 20: case 21: case 27: problems = UnknownIssuer; break;
    case 9: problems = NotYetValid; break;
    case 10: problems = Expired; break;
    case 23: problems = Revoked; break;
    case 28: problems = DistrustedIssuer; break;
    case 62: case 64: problems = OtherSite; break;
    case 66: case 67: case 68: problems = Insecure; break;
    }
    if (certificate) {
        const auto when = CertVerifyTimeValidity(nullptr, certificate->pCertInfo);
        if (when) problems |= when < 0 ? NotYetValid : Expired;
        if (!names(*certificate->pCertInfo, host)) problems |= OtherSite;
    }
    return problems;
}

void answer(WKAuthenticationChallengeRef challenge, bool accept)
{
    const auto listener = WKAuthenticationChallengeGetDecisionListener(challenge);
    if (!accept) return WKAuthenticationDecisionListenerRejectProtectionSpaceAndContinue(listener);
    // The engine asks for the page again and takes exactly this certificate.
    // The name is only there for the answer not to be empty.
    const auto credential = adopt(WKCredentialCreate(wkString(L"accepted").get(), wkString(L"").get(), kWKCredentialPersistenceNone));
    WKAuthenticationDecisionListenerUseCredential(listener, credential.get());
}
}

// The engine has them as PEM.
CertificateChain certificateChain(WKArrayRef list)
{
    CertificateChain chain;
    for (size_t i = 0; list && i < WKArrayGetSize(list); ++i) {
        const auto data = static_cast<WKDataRef>(WKArrayGetItemAtIndex(list, i));
        const auto* text = reinterpret_cast<const char*>(WKDataGetBytes(data));
        const auto length = DWORD(WKDataGetSize(data));
        std::vector<BYTE> bytes;
        DWORD size = 0;
        if (length && CryptStringToBinaryA(text, length, CRYPT_STRING_BASE64HEADER, nullptr, &size, nullptr, nullptr)) {
            bytes.resize(size);
            if (CryptStringToBinaryA(text, length, CRYPT_STRING_BASE64HEADER, bytes.data(), &size, nullptr, nullptr)) bytes.resize(size);
            else bytes.clear();
        }
        // One that cannot be read counts as none at all: the others would
        // stand in its place.
        if (bytes.empty()) return {};
        chain.push_back(std::move(bytes));
    }
    return chain;
}

std::string certificateHash(const std::vector<BYTE>& bytes)
{
    BYTE hash[32];
    DWORD size = sizeof(hash);
    if (bytes.empty() || !CryptHashCertificate2(BCRYPT_SHA256_ALGORITHM, 0, nullptr, bytes.data(), DWORD(bytes.size()), hash, &size)) return {};
    std::string text;
    for (DWORD i = 0; i < size; ++i) {
        text += "0123456789abcdef"[hash[i] >> 4];
        text += "0123456789abcdef"[hash[i] & 15];
    }
    return text;
}

// The certificates that were accepted for the host, for this kind of window or
// in the tab's off-the-record visit.
std::vector<std::string> Application::acceptedCertificates(const Tab& tab, const std::string& host) const
{
    std::vector<std::string> accepted;
    if (!tab.window.tor) accepted = profile.AcceptedCertificates(host, std::time(nullptr));
    if (!tab.apart()) return accepted;
    const auto& own = tab.offTheRecord ? tab.offTheRecord->certificates : tab.window.tor ? torCertificates : privateCertificates;
    if (const auto found = own.find(host); found != own.end()) accepted.insert(accepted.end(), found->second.begin(), found->second.end());
    return accepted;
}

// The engine asks about a certificate it could not verify. Not for a site that
// allows no way past one (HSTS): that load fails without a question.
bool Tab::askedAboutCertificate(WKAuthenticationChallengeRef challenge)
{
    const auto space = WKAuthenticationChallengeGetProtectionSpace(challenge);
    if (WKProtectionSpaceGetAuthenticationScheme(space) != kWKProtectionSpaceAuthenticationSchemeServerTrustEvaluationRequested) return false;
    if (WKProtectionSpaceGetIsProxy(space)) {
        answer(challenge, false);
        return true;
    }
    auto refused = std::make_shared<RefusedCertificate>();
    refused->host = hostOf(utf8(string(adopt(WKProtectionSpaceCopyHost(space)).get())));
    refused->chain = certificateChain(adopt(WKProtectionSpaceCopyCertificateChain(space)).get());
    auto& failure = refused->failure;
    failure.host = refused->host;
    failure.window = kindOf(*this);
    failure.forbidden = false;
    failure.accepted = window.app.acceptedCertificates(*this, refused->host);
    // The page itself, or something that a page embeds.
    const auto going = page ? urlString(adopt(WKPageCopyProvisionalURL(page)).get()) : std::string();
    failure.page = !going.empty() && hostOf(AddressHost(going)) == refused->host && portOf(going) == WKProtectionSpaceGetPort(space);
    if (!refused->chain.empty()) {
        const auto& own = refused->chain.front();
        failure.sha256 = certificateHash(own);
        const auto* certificate = CertCreateCertificateContext(X509_ASN_ENCODING, own.data(), DWORD(own.size()));
        failure.problems = problemsOf(WKProtectionSpaceGetCertificateVerificationError(space), certificate, refused->host);
        if (certificate) CertFreeCertificateContext(certificate);
    }
    refused->warning = WarnOfCertificate(failure);
    if (failure.page) refusedCertificate = refused;
    answer(challenge, refused->warning.passes);
    return true;
}

// The texts of the page in place of the site.
void Tab::explainCertificate(const std::string& url)
{
    const auto host = hostOf(AddressHost(url));
    if (refusedCertificate && refusedCertificate->host != host) refusedCertificate.reset();
    CertificateFailure failure;
    failure.host = host;
    failure.window = kindOf(*this);
    // Without a question the site forbids it.
    failure.forbidden = !refusedCertificate;
    auto warning = refusedCertificate && !refusedCertificate->warning.passes ? refusedCertificate->warning : WarnOfCertificate(failure);
    errorTitle = wide(warning.title);
    error.clear();
    // The last paragraph, on when to go on, comes with the question.
    if (warning.offered) warning.paragraphs.pop_back();
    for (const auto& paragraph : warning.paragraphs) error += (error.empty() ? L"" : L"\n\n") + wide(paragraph);
    const bool date = refusedCertificate && refusedCertificate->failure.problems & (certificateproblem::Expired | certificateproblem::NotYetValid);
    errorDetail = date ? L"Is this computer’s clock right?" : L"";
}

// The page came with a certificate that was accepted, not verified.
bool Tab::onAcceptedCertificate() const
{
    const auto url = arrivedURL();
    if (!page || !url.starts_with("https:")) return false;
    const auto accepted = window.app.acceptedCertificates(*this, hostOf(AddressHost(url)));
    if (accepted.empty()) return false;
    const auto chain = certificateChain(adopt(WKSummitCopyCertificateChain(page)).get());
    // Without the certificate nothing says that it was verified.
    return chain.empty() || std::ranges::find(accepted, certificateHash(chain.front())) != accepted.end();
}

std::optional<TranslationNotice> Window::certificateNotice() const
{
    const auto* current = tab();
    if (!current || !current->failed || !current->unverified || !current->refusedCertificate || !current->refusedCertificate->warning.offered) return std::nullopt;
    const auto& refused = *current->refusedCertificate;
    const auto host = DisplayText(refused.host, 60);
    return TranslationNotice { refused.warning.changed ? "The certificate of " + host + " is not the one you accepted." : "The certificate of " + host + " could not be verified.",
        { { "Continue…", kContinue }, { "Show Certificate…", kShow } } };
}

bool Window::certificateCommand(const std::string& command)
{
    if ((command != kContinue && command != kShow) || !certificateNotice()) return false;
    auto& current = *tab();
    const auto refused = current.refusedCertificate;
    if (command == kShow) {
        showCertificates(hwnd, current.record.url, refused->chain, false);
        return true;
    }
    const auto id = current.id;
    if (!askQuestion(hwnd, wide(refused->warning.title), wide(refused->warning.paragraphs.back()), wide(DisplayText(refused->warning.button, 80)), nullptr, nullptr, nullptr, true)) return true;
    // The tab can have gone on while the question was open.
    if (!tab() || tab()->id != id || tab()->refusedCertificate != refused) return true;
    const auto& hash = refused->failure.sha256;
    if (current.offTheRecord) current.offTheRecord->certificates[refused->host].insert(hash);
    else if (tor) app.torCertificates[refused->host].insert(hash);
    else if (privateMode) app.privateCertificates[refused->host].insert(hash);
    else {
        const auto now = std::time(nullptr);
        std::erase_if(app.profile.trustedCertificates, [&](const auto& saved) { return TrustedCertificateExpired(saved, now); });
        TrustedCertificate certificate { refused->host, hash, {}, now };
        app.profile.TrustCertificate(certificate);
        app.schedule();
    }
    current.refusedCertificate.reset();
    current.navigate(current.record.url, true);
    noticeChanged(current);
    return true;
}
}
