/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
#include "WindowsTrust.h"
#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS
#include <windows.h>
#include <wincrypt.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <cstring>
#include <memory>
#include <vector>

namespace Summit {
namespace {

struct CloseStore {
    void operator()(HCERTSTORE store) const { CertCloseStore(store, 0); }
};
using Store = std::unique_ptr<void, CloseStore>;
using Certificate = std::unique_ptr<const CERT_CONTEXT, decltype(&CertFreeCertificateContext)>;
using Chain = std::unique_ptr<const CERT_CHAIN_CONTEXT, decltype(&CertFreeCertificateChain)>;

static Certificate encode(X509* input)
{
    unsigned char* der = nullptr;
    int size = i2d_X509(input, &der);
    auto* cert = size > 0 ? CertCreateCertificateContext(X509_ASN_ENCODING, der, size) : nullptr;
    OPENSSL_free(der);
    return Certificate(cert, CertFreeCertificateContext);
}

// curl imports the roots currently installed on the machine. A clean Windows
// profile has only a subset. Ask the Windows chain engine to obtain a missing
// root under the user's normal update policy. Never trust a peer-supplied
// certificate solely because it was included in the handshake.
static void loadMissingRoot(X509_STORE_CTX* ctx, bool mayRequest)
{
    auto* leaf = X509_STORE_CTX_get0_cert(ctx);
    if (!leaf) return;
    auto* untrusted = X509_STORE_CTX_get0_untrusted(ctx);
    int count = sk_X509_num(untrusted);
    auto* last = count > 0 ? sk_X509_value(untrusted, count - 1) : leaf;
    X509* issuer = nullptr;
    int found = X509_STORE_CTX_get1_issuer(&issuer, ctx, last);
    X509_free(issuer);
    if (found != 0) return;

    auto cert = encode(leaf);
    Store intermediates(CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, 0, nullptr));
    if (!cert || !intermediates) return;
    for (int i = 0; i < count; ++i) {
        auto other = encode(sk_X509_value(untrusted, i));
        if (other) CertAddCertificateContextToStore(intermediates.get(), other.get(), CERT_STORE_ADD_USE_EXISTING, nullptr);
    }
    char purpose[] = szOID_PKIX_KP_SERVER_AUTH;
    LPSTR usages[] = { purpose };
    CERT_CHAIN_PARA options {};
    options.cbSize = sizeof options;
    options.RequestedUsage = { USAGE_MATCH_TYPE_AND, { 1, usages } };
    options.dwUrlRetrievalTimeout = 3000;
    PCCERT_CHAIN_CONTEXT rawChain = nullptr;
    // Avoid initiating independent requests to issuer URLs in a site certificate.
    if (!CertGetCertificateChain(nullptr, cert.get(), nullptr, intermediates.get(), &options,
            CERT_CHAIN_DISABLE_AIA | (mayRequest ? 0 : CERT_CHAIN_DISABLE_AUTH_ROOT_AUTO_UPDATE | CERT_CHAIN_CACHE_ONLY_URL_RETRIEVAL), nullptr, &rawChain))
        return;
    Chain chain(rawChain, CertFreeCertificateChain);
    if (chain->TrustStatus.dwErrorStatus || !chain->cChain) return;
    auto* path = chain->rgpChain[0];
    if (path->cElement < 2) return;
    auto* root = path->rgpElement[path->cElement - 1]->pCertContext;
    Store trusted(CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
        CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG, L"ROOT"));
    if (!trusted) return;
    Certificate anchor(CertFindCertificateInStore(trusted.get(), X509_ASN_ENCODING, 0,
        CERT_FIND_EXISTING, root, nullptr), CertFreeCertificateContext);
    if (!anchor) return;
    const unsigned char* der = anchor->pbCertEncoded;
    if (auto* parsed = d2i_X509(nullptr, &der, anchor->cbCertEncoded)) {
        X509_STORE_add_cert(X509_STORE_CTX_get0_store(ctx), parsed);
        X509_free(parsed);
    }
}

static int verifyWith(X509_STORE_CTX* ctx, bool mayRequest)
{
    ERR_set_mark();
    loadMissingRoot(ctx, mayRequest);
    ERR_pop_to_mark();
    // Always run OpenSSL verification with the original SSL parameters,
    // WebKit callbacks and curl's separate hostname check.
    return X509_verify_cert(ctx);
}

static int verify(X509_STORE_CTX* ctx, void*)
{
    return verifyWith(ctx, true);
}

// A certificate that Windows, a person or a company has put among the
// untrusted ones. When their list can't be read, nothing is.
static bool isDistrusted(X509_STORE_CTX* ctx)
{
    Store distrusted(CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0,
        CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG | CERT_STORE_OPEN_EXISTING_FLAG, L"Disallowed"));
    if (!distrusted) return false;
    auto* chain = X509_STORE_CTX_get0_chain(ctx);
    for (int i = 0; i < static_cast<int>(sk_X509_num(chain)); ++i) {
        auto cert = encode(sk_X509_value(chain, i));
        if (!cert) return true;
        if (Certificate(CertFindCertificateInStore(distrusted.get(), X509_ASN_ENCODING, 0, CERT_FIND_EXISTING, cert.get(), nullptr), CertFreeCertificateContext)) return true;
    }
    return false;
}

static int verifyWithoutRequests(X509_STORE_CTX* ctx, void*)
{
    int result = verifyWith(ctx, false);
    if (result <= 0 || !isDistrusted(ctx)) return result;
    X509_STORE_CTX_set_error(ctx, X509_V_ERR_CERT_REJECTED);
    return 0;
}

static bool isForServers(PCCERT_CONTEXT cert)
{
    if (CertVerifyTimeValidity(nullptr, cert->pCertInfo)) return false;
    DWORD size = 0;
    if (!CertGetEnhancedKeyUsage(cert, 0, nullptr, &size)) return false;
    std::vector<BYTE> buffer(size);
    auto* usage = reinterpret_cast<CERT_ENHKEY_USAGE*>(buffer.data());
    SetLastError(0);
    if (!CertGetEnhancedKeyUsage(cert, 0, usage, &size)) return false;
    // None named: good for everything if there is no such list, else for nothing.
    if (!usage->cUsageIdentifier) return GetLastError() == DWORD(CRYPT_E_NOT_FOUND);
    for (DWORD i = 0; i < usage->cUsageIdentifier; ++i) {
        if (!strcmp(usage->rgpszUsageIdentifier[i], szOID_PKIX_KP_SERVER_AUTH) || !strcmp(usage->rgpszUsageIdentifier[i], szOID_ANY_ENHANCED_KEY_USAGE)) return true;
    }
    return false;
}

} // namespace

std::string trustedRootsPEM()
{
    std::string pem;
    Store trusted(CertOpenSystemStoreW(0, L"ROOT"));
    if (!trusted) return pem;
    PCCERT_CONTEXT cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(trusted.get(), cert))) {
        if (!isForServers(cert)) continue;
        DWORD length = 0;
        constexpr DWORD format = CRYPT_STRING_BASE64HEADER | CRYPT_STRING_NOCR;
        if (!CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, format, nullptr, &length)) continue;
        std::string text(length, '\0');
        if (!CryptBinaryToStringA(cert->pbCertEncoded, cert->cbCertEncoded, format, text.data(), &length)) continue;
        text.resize(length);
        pem += text;
    }
    return pem;
}

void enableWindowsRootUpdates(SSL_CTX* ctx)
{
    SSL_CTX_set_cert_verify_callback(ctx, verify, nullptr);
}

void enableInstalledWindowsRoots(SSL_CTX* ctx)
{
    SSL_CTX_set_cert_verify_callback(ctx, verifyWithoutRequests, nullptr);
}

} // namespace Summit
