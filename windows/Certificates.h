#pragma once

#include "Browser.h"
#include "core/CertificateWarning.h"

namespace summit::win {

using CertificateChain = std::vector<std::vector<BYTE>>; // DER, the site's own first

// What a load that ended over the site's certificate leaves with its tab.
struct RefusedCertificate {
    std::string host;
    CertificateFailure failure;
    CertificateWarning warning;
    CertificateChain chain;
};

// Those of a list the engine gave; empty when one cannot be read.
CertificateChain certificateChain(WKArrayRef);
// Lower-case hex SHA-256; empty when it cannot be computed.
std::string certificateHash(const std::vector<BYTE>&);
// The certificate and its issuers as a dialog (SitePanel.cpp).
void showCertificates(HWND owner, const std::string& url, const CertificateChain&, bool verified);
}
