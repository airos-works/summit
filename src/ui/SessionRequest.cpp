// A request with a page's cookies (SessionRequest.h).
#if SUMMIT_MODERN_WEBKIT
#include "SessionRequest.h"
#include "core/NetworkSettings.h"
#include <Looper.h>
#include <Message.h>
#include <MessageRunner.h>
#include <WebKit/WebKitEmbedding.h>
#include <WebKit/WebKitView.h>
#include <curl/curl.h>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>
#include <algorithm>
#include <memory>
#include <mutex>

namespace summit {
namespace {
constexpr uint32 kNoCookies = 'srnc';

struct Body {
    std::string text;
    size_t limit = 0;
    bool tooLong = false;
};
size_t Receive(char* data, size_t size, size_t count, void* context)
{
    auto& body = *static_cast<Body*>(context);
    if (body.text.size() + size * count > body.limit) {
        body.tooLong = true;
        return 0;
    }
    body.text.append(data, size * count);
    return size * count;
}

std::string Sha256(const unsigned char* data, size_t size)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (EVP_Digest(data, size, digest, &length, EVP_sha256(), nullptr) != 1) return {};
    return std::string(reinterpret_cast<const char*>(digest), length);
}

// The key of the certificate the server shows, as curl pins it, if the user
// accepted that certificate; empty otherwise. Only connects: nothing is asked.
std::string AcceptedKey(const std::string& url, const std::vector<std::string>& accepted)
{
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) return {};
    auto* handle = curl.get();
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(handle, CURLOPT_CONNECT_ONLY, 1L);
    curl_easy_setopt(handle, CURLOPT_CERTINFO, 1L);
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_certinfo* shown = nullptr;
    if (curl_easy_perform(handle) != CURLE_OK || curl_easy_getinfo(handle, CURLINFO_CERTINFO, &shown) != CURLE_OK
        || !shown || shown->num_of_certs < 1)
        return {};
    // The first one is the server's own.
    for (auto* entry = shown->certinfo[0]; entry; entry = entry->next) {
        const std::string text = entry->data;
        if (!text.starts_with("Cert:")) continue;
        std::unique_ptr<BIO, decltype(&BIO_free_all)> input(BIO_new_mem_buf(text.data() + 5, int(text.size() - 5)), BIO_free_all);
        std::unique_ptr<X509, decltype(&X509_free)> certificate(input ? PEM_read_bio_X509(input.get(), nullptr, nullptr, nullptr) : nullptr, X509_free);
        if (!certificate) return {};
        unsigned char* der = nullptr;
        int size = i2d_X509(certificate.get(), &der);
        if (size <= 0) return {};
        const auto digest = Sha256(der, size_t(size));
        OPENSSL_free(der);
        std::string hex;
        for (const unsigned char byte : digest) {
            hex += "0123456789abcdef"[byte >> 4];
            hex += "0123456789abcdef"[byte & 15];
        }
        if (hex.empty() || std::find(accepted.begin(), accepted.end(), hex) == accepted.end()) return {};
        der = nullptr;
        size = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(certificate.get()), &der);
        if (size <= 0) return {};
        const auto key = Sha256(der, size_t(size));
        OPENSSL_free(der);
        unsigned char text64[64];
        if (key.size() != 32 || EVP_EncodeBlock(text64, reinterpret_cast<const unsigned char*>(key.data()), int(key.size())) <= 0) return {};
        return "sha256//" + std::string(reinterpret_cast<const char*>(text64));
    }
    return {};
}

SessionResponse Get(const std::string& url, const std::string& accept, const std::string& cookies, size_t limit,
    const std::vector<std::string>& accepted)
{
    static std::once_flag initialized;
    std::call_once(initialized, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    SessionResponse response;
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> curl(curl_easy_init(), curl_easy_cleanup);
    if (!curl) {
        response.error = "Could not start the request.";
        return response;
    }
    auto* handle = curl.get();
    Body body;
    body.limit = limit;
    curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
    network::ApplyToCurl(handle, url);
    curl_easy_setopt(handle, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(handle, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(handle, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Receive);
    curl_easy_setopt(handle, CURLOPT_WRITEDATA, &body);
    if (!cookies.empty()) curl_easy_setopt(handle, CURLOPT_COOKIE, cookies.c_str());
    auto* headers = curl_slist_append(nullptr, ("Accept: " + accept).c_str());
    curl_easy_setopt(handle, CURLOPT_HTTPHEADER, headers);
    auto result = curl_easy_perform(handle);
    if (result == CURLE_PEER_FAILED_VERIFICATION && !accepted.empty()) {
        if (const auto key = AcceptedKey(url, accepted); !key.empty()) {
            // In place of the usual check: only the holder of that
            // certificate's key. The cookies go out after the handshake.
            curl_easy_setopt(handle, CURLOPT_PINNEDPUBLICKEY, key.c_str());
            curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
            result = curl_easy_perform(handle);
        }
    }
    curl_slist_free_all(headers);
    if (result != CURLE_OK) {
        response.error = body.tooLong ? "The answer is too long." : curl_easy_strerror(result);
        return response;
    }
    long status = 0;
    curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
    response.status = int(status);
    response.body = std::move(body.text);
    return response;
}

// Waits for the cookies, asks, answers and goes.
class Request final : public BLooper {
public:
    Request(std::string url, std::string accept, size_t limit, std::vector<std::string> accepted, std::function<void(SessionResponse)> done)
        : BLooper("session request", B_LOW_PRIORITY), fURL(std::move(url)), fAccept(std::move(accept)), fLimit(limit),
          fAccepted(std::move(accepted)), fDone(std::move(done))
    {
        BMessage late(kNoCookies);
        fLate = std::make_unique<BMessageRunner>(BMessenger(this), &late, 10000000, 1);
    }
    void MessageReceived(BMessage* message) override
    {
        if (message->what != B_WEBKIT_COOKIES && message->what != kNoCookies) {
            BLooper::MessageReceived(message);
            return;
        }
        SessionResponse response;
        if (message->what == kNoCookies || message->HasString("error")) response.error = "The page's session did not answer.";
        else {
            std::string cookies;
            BMessage cookie;
            for (int32 i = 0; message->FindMessage("cookie", i, &cookie) == B_OK; ++i)
                cookies += (cookies.empty() ? "" : "; ") + std::string(cookie.GetString("name", "")) + "=" + cookie.GetString("value", "");
            response = Get(fURL, fAccept, cookies, fLimit, fAccepted);
        }
        fDone(std::move(response));
        Quit();
    }

private:
    std::string fURL, fAccept;
    size_t fLimit;
    std::vector<std::string> fAccepted;
    std::function<void(SessionResponse)> fDone;
    std::unique_ptr<BMessageRunner> fLate;
};
}

void GetWithSession(BWebKitView* view, const std::string& url, const std::string& accept, size_t limit,
    std::vector<std::string> accepted, std::function<void(SessionResponse)> done)
{
    auto* request = new Request(url, accept, limit, std::move(accepted), std::move(done));
    BMessenger target(request);
    request->Run();
    if (view) view->GetCookies(url.c_str(), target, 1);
    else target.SendMessage(kNoCookies);
}
}
#endif
