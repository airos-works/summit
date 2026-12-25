#include "LocalAuthorities.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <set>

namespace summit::desktop {

namespace {

using Certificate = std::unique_ptr<X509, decltype(&X509_free)>;
using Memory = std::unique_ptr<BIO, decltype(&BIO_free)>;

std::string ReadFile(const std::filesystem::path& path, uintmax_t limit)
{
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error) || std::filesystem::file_size(path, error) > limit || error)
        return { };
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), { });
}

// The certificates of a PEM text (p11-kit's files have PEM blocks too), or
// the one a DER file is.
void EachCertificate(std::string_view data, const std::function<void(X509*)>& found)
{
    if (data.empty())
        return;
    if (data.find("-----BEGIN ") == std::string_view::npos) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
        if (Certificate certificate(d2i_X509(nullptr, &bytes, static_cast<long>(data.size())), X509_free); certificate)
            found(certificate.get());
        ERR_clear_error();
        return;
    }
    Memory memory(BIO_new_mem_buf(data.data(), static_cast<int>(data.size())), BIO_free);
    while (memory) {
        Certificate certificate(PEM_read_bio_X509(memory.get(), nullptr, nullptr, nullptr), X509_free);
        if (!certificate)
            break;
        found(certificate.get());
    }
    ERR_clear_error();
}

std::string Digest(X509* certificate)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned length = 0;
    return X509_digest(certificate, EVP_sha256(), digest, &length) ? std::string(reinterpret_cast<char*>(digest), length) : std::string();
}

std::string Name(X509* certificate)
{
    for (int part : { NID_commonName, NID_organizationName }) {
        X509_NAME* subject = X509_get_subject_name(certificate);
        const int at = X509_NAME_get_index_by_NID(subject, part, -1);
        if (at < 0)
            continue;
        unsigned char* text = nullptr;
        const int length = ASN1_STRING_to_UTF8(&text, X509_NAME_ENTRY_get_data(X509_NAME_get_entry(subject, at)));
        std::string name = length > 0 ? std::string(reinterpret_cast<char*>(text), length) : std::string();
        OPENSSL_free(text);
        if (!name.empty())
            return name;
    }
    return "an authority without a name";
}

std::string Pem(X509* certificate)
{
    Memory memory(BIO_new(BIO_s_mem()), BIO_free);
    char* data = nullptr;
    if (!memory || PEM_write_bio_X509(memory.get(), certificate) != 1)
        return { };
    const long length = BIO_get_mem_data(memory.get(), &data);
    return length > 0 ? std::string(data, length) : std::string();
}

}

AuthorityPlaces AuthorityPlaces::system()
{
    return {
        // Debian and Ubuntu; Fedora; openSUSE; Arch.
        { "/usr/local/share/ca-certificates", "/etc/pki/ca-trust/source/anchors", "/etc/pki/trust/anchors", "/etc/ca-certificates/trust-source/anchors" },
        { "/etc/ssl/certs/ca-certificates.crt", "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", "/etc/pki/tls/certs/ca-bundle.crt",
            "/etc/ssl/ca-bundle.pem", "/etc/ssl/cert.pem" }
    };
}

std::vector<LocalAuthority> LocalAuthorities(std::string_view known, const AuthorityPlaces& places)
{
    std::vector<LocalAuthority> added;
    std::vector<std::string> files;
    for (const auto& folder : places.folders) {
        std::error_code error;
        for (std::filesystem::recursive_directory_iterator file(folder, error), end; !error && file != end && files.size() < 1000; file.increment(error)) {
            if (auto data = ReadFile(file->path(), 1 << 20); !data.empty())
                files.push_back(std::move(data));
        }
    }
    if (files.empty())
        return added;

    std::set<std::string> trusted, seen;
    for (const auto& bundle : places.bundles) {
        EachCertificate(ReadFile(bundle, 16 << 20), [&](X509* certificate) { trusted.insert(Digest(certificate)); });
        if (!trusted.empty())
            break;
    }
    EachCertificate(known, [&](X509* certificate) { seen.insert(Digest(certificate)); });
    for (const auto& file : files) {
        EachCertificate(file, [&](X509* certificate) {
            const auto digest = Digest(certificate);
            // 1: a certificate that says it is an authority's.
            if (digest.empty() || !trusted.contains(digest) || X509_check_ca(certificate) != 1 || !seen.insert(digest).second)
                return;
            if (auto pem = Pem(certificate); !pem.empty())
                added.push_back({ Name(certificate), std::move(pem) });
        });
    }
    return added;
}

}
