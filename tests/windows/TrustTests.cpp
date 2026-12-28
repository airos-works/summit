// Run against explicitly supplied endpoints. Prefix a URL with ! to require
// certificate rejection. Any HTTP status means the TLS handshake completed.
// With --installed exercise the roots and verification callback used by
// TURN over TLS. Test a trusted server, an untrusted one and a wrong name.
#include "WindowsTrust.h"
#include <curl/curl.h>
#include <cstdio>
#include <memory>
#include <string_view>

int main(int argc, char** argv)
{
    if (argc < 2 || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return 2;
    bool installed = std::string_view(argv[1]) == "--installed";
    std::string roots;
    if (installed) {
        roots = Summit::trustedRootsPEM();
        if (roots.empty() || argc < 3)
            return 2;
    }
    int failures = 0;
    for (int i = installed ? 2 : 1; i < argc; ++i) {
        bool reject = argv[i][0] == '!';
        auto url = argv[i] + reject;
        std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> easy(curl_easy_init(), curl_easy_cleanup);
        if (!easy || !std::string_view(url).starts_with("https://")) return 2;
        auto* handle = easy.get();
        char error[CURL_ERROR_SIZE] {};
        curl_easy_setopt(handle, CURLOPT_URL, url);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
        curl_easy_setopt(handle, CURLOPT_TIMEOUT, 20L);
        curl_easy_setopt(handle, CURLOPT_ERRORBUFFER, error);
        curl_easy_setopt(handle, CURLOPT_NOBODY, 1L);
        curl_easy_setopt(handle, CURLOPT_HEADERFUNCTION, +[](char*, size_t n, size_t size, void*) { return n * size; });
        curl_blob authorities { roots.data(), roots.size(), CURL_BLOB_COPY };
        if (installed) {
            if (curl_easy_setopt(handle, CURLOPT_CAINFO_BLOB, &authorities) != CURLE_OK)
                return 2;
        } else
            curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
        curl_easy_setopt(handle, CURLOPT_SSL_CTX_DATA, &installed);
        curl_easy_setopt(handle, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* context, void* data) {
            auto setup = *static_cast<bool*>(data) ? Summit::enableInstalledWindowsRoots : Summit::enableWindowsRootUpdates;
            setup(static_cast<ssl_ctx_st*>(context));
            return CURLE_OK;
        });
        auto code = curl_easy_perform(handle);
        bool ok = code == (reject ? CURLE_PEER_FAILED_VERIFICATION : CURLE_OK);
        failures += !ok;
        std::printf("%s %s %d %s\n", ok ? "PASS" : "FAIL", url, code, error);
    }
    curl_global_cleanup();
    return failures ? 1 : 0;
}
