#include "IdentityCheck.h"
#include "DialogLook.h"
#include "Browser.h"
#include "Sync.h"

#define SECURITY_WIN32
#include <ntsecapi.h>
#include <objbase.h>
#include <security.h>
#include <sddl.h>
#include <wincred.h>

namespace summit::win {
namespace {
constexpr ULONGLONG kCounts = 60 * 1000;
constexpr NTSTATUS kAccountRestriction = NTSTATUS(0xC000006E);

// A user's SID, from a token.
std::vector<BYTE> userOf(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> data(size);
    if (!size || !GetTokenInformation(token, TokenUser, data.data(), size, &size)) return {};
    const auto sid = reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid;
    std::vector<BYTE> copy(GetLengthSid(sid));
    return CopySid(DWORD(copy.size()), copy.data(), sid) ? copy : std::vector<BYTE>();
}

std::vector<BYTE> currentUser()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return {};
    auto user = userOf(token);
    CloseHandle(token);
    return user;
}

bool same(std::vector<BYTE>& a, std::vector<BYTE>& b)
{
    return !a.empty() && !b.empty() && EqualSid(a.data(), b.data());
}

// Windows refuses to sign in with an empty password from here, and says so
// only when it is the right one. Whoever may use this computer without a
// password needs none here.
bool emptyPassword(void* buffer, ULONG size, std::vector<BYTE>& user)
{
    wchar_t name[CREDUI_MAX_USERNAME_LENGTH + 1] {}, domain[CREDUI_MAX_DOMAIN_TARGET_LENGTH + 1] {}, password[CREDUI_MAX_PASSWORD_LENGTH + 1] {};
    DWORD nameSize = DWORD(std::size(name)), domainSize = DWORD(std::size(domain)), passwordSize = DWORD(std::size(password));
    if (!CredUnPackAuthenticationBufferW(CRED_PACK_PROTECTED_CREDENTIALS, buffer, size, name, &nameSize, domain, &domainSize, password, &passwordSize)) return false;
    const bool empty = !*password;
    SecureZeroMemory(password, sizeof(password));
    if (!empty) return false;
    const std::wstring account = *domain && !std::wcschr(name, L'\\') ? std::wstring(domain) + L"\\" + name : name;
    BYTE sid[SECURITY_MAX_SID_SIZE];
    wchar_t place[256];
    DWORD sidSize = sizeof(sid), placeSize = DWORD(std::size(place));
    SID_NAME_USE use;
    if (!LookupAccountNameW(nullptr, account.c_str(), sid, &sidSize, place, &placeSize, &use)) return false;
    std::vector<BYTE> named(sid, sid + GetLengthSid(sid));
    return same(named, user);
}

enum class Answer { Yes, No, Wrong, Failed };

// The system's own question, and a sign-in with its answer.
Answer askWindows(HWND owner, const std::wstring& reason, DWORD error, bool& empty)
{
    auto user = currentUser();
    HANDLE lsa = nullptr;
    if (user.empty() || LsaConnectUntrusted(&lsa)) return Answer::Failed;
    std::unique_ptr<void, decltype(&LsaDeregisterLogonProcess)> closing(lsa, LsaDeregisterLogonProcess);
    char negotiate[] = NEGOSSP_NAME_A;
    LSA_STRING package { USHORT(sizeof(negotiate) - 1), USHORT(sizeof(negotiate)), negotiate };
    ULONG authentication = 0;
    if (LsaLookupAuthenticationPackage(lsa, &package, &authentication)) return Answer::Failed;
    CREDUI_INFOW look { sizeof(look), owner, reason.c_str(), L"Summit" };
    void* buffer = nullptr;
    ULONG size = 0;
    const auto shown = CredUIPromptForWindowsCredentialsW(&look, error, &authentication, nullptr, 0, &buffer, &size, nullptr, CREDUIWIN_ENUMERATE_CURRENT_USER);
    if (shown == ERROR_CANCELLED) return Answer::No;
    if (shown != ERROR_SUCCESS || !buffer) return Answer::Failed;
    char name[] = "Summit";
    LSA_STRING origin { USHORT(sizeof(name) - 1), USHORT(sizeof(name)), name };
    TOKEN_SOURCE source { "Summit", {} };
    AllocateLocallyUniqueId(&source.SourceIdentifier);
    void* profile = nullptr;
    ULONG profileSize = 0;
    LUID session {};
    HANDLE token = nullptr;
    QUOTA_LIMITS quotas {};
    NTSTATUS detail = 0;
    const auto status = LsaLogonUser(lsa, &origin, Interactive, authentication, buffer, size, nullptr, &source, &profile, &profileSize, &session, &token, &quotas, &detail);
    auto answer = Answer::Wrong;
    if (!status) {
        // Someone else's password says nothing about this account.
        auto signedIn = userOf(token);
        if (same(signedIn, user)) answer = Answer::Yes;
        CloseHandle(token);
    } else if (status == kAccountRestriction && emptyPassword(buffer, size, user)) {
        answer = Answer::Yes;
        empty = true;
    }
    if (profile) LsaFreeReturnBuffer(profile);
    SecureZeroMemory(buffer, size);
    CoTaskMemFree(buffer);
    return answer;
}
}

bool IdentityCheck::confirm(HWND owner, const wchar_t* reason)
{
    if (confirmed && GetTickCount64() - confirmed < kCounts) return true;
    confirmed = 0;
    empty = false;
    bool yes = false;
    if (hello.available()) yes = hello.verify(owner, reason);
    else {
        const auto text = std::wstring(reason) + L". Windows asks for the password you sign in to this computer with.";
        auto answer = Answer::Wrong;
        for (int attempt = 0; attempt < 5 && answer == Answer::Wrong; ++attempt)
            answer = askWindows(owner, text, attempt ? ERROR_LOGON_FAILURE : ERROR_SUCCESS, empty);
        if (answer == Answer::Failed)
            showMessage(owner, L"Windows could not ask who you are, so the password stays hidden.", L"Summit", MB_ICONWARNING);
        yes = answer == Answer::Yes;
    }
    if (yes) confirmed = GetTickCount64();
    return yes;
}
}
