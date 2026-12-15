/* Copyright (C) 2026 air/OS contributors. SPDX-License-Identifier: BSD-2-Clause */

#include "config.h"

#if USE(SUMMIT) && PLATFORM(WIN) && ENABLE(WEB_AUTHN) && USE(SUMMIT_PASSKEYS)

#include "PasskeyShimWPE.h"
#include "PasskeysWin.h"
#include "WKAPICast.h"
#include "WebPageProxy.h"
#include <cstring>
#include <map>
#include <mutex>
#include <wtf/NeverDestroyed.h>

namespace {

// BKey's temporary in-process buffer. The shell owns the persistent format.
// Pack only the used bytes, since listing a keyring can visit many accounts.
struct Header {
    int64_t created;
    uint32_t flags;
    uint32_t lengths[7];
};

bool pack(const WinPasskey& item, std::vector<uint8_t>& bytes)
{
    const WinPasskeyBytes fields[] { item.id, item.handle, item.key, item.prf, item.blob,
        { item.user, strlen(item.user) + 1 }, { item.display, strlen(item.display) + 1 } };
    Header header { item.created, static_cast<uint32_t>(item.hidden | (item.eligible << 1) | (item.backedUp << 2)), { } };
    size_t size = sizeof(header);
    for (size_t i = 0; i < std::size(fields); ++i) {
        if (fields[i].size > 16384 || (fields[i].size && !fields[i].data))
            return false;
        size += fields[i].size;
        header.lengths[i] = static_cast<uint32_t>(fields[i].size);
    }
    bytes.resize(size);
    memcpy(bytes.data(), &header, sizeof(header));
    auto* cursor = bytes.data() + sizeof(header);
    for (auto field : fields) {
        if (field.size)
            memcpy(cursor, field.data, field.size);
        cursor += field.size;
    }
    return true;
}

bool unpack(const uint8_t* data, size_t size, WinPasskey& item)
{
    Header header;
    if (!data || size < sizeof(header))
        return false;
    memcpy(&header, data, sizeof(header));
    size -= sizeof(header);
    auto* cursor = reinterpret_cast<const char*>(data + sizeof(header));
    WinPasskeyBytes fields[7];
    for (size_t i = 0; i < std::size(fields); ++i) {
        auto length = header.lengths[i];
        if (length > size || (i >= 5 && (!length || cursor[length - 1])))
            return false;
        fields[i] = { cursor, length };
        cursor += length;
        size -= length;
    }
    item = { fields[0], fields[1], fields[2], fields[3], fields[4], fields[5].data, fields[6].data,
        header.created, !!(header.flags & 1), !!(header.flags & 2), !!(header.flags & 4) };
    return !size;
}

std::mutex storeLock;
WinPasskeyStore store;

} // namespace

status_t BMessage::Flatten(BMallocIO* output) const
{
    auto field = [&](const char* name) -> WinPasskeyBytes {
        const void* data = nullptr;
        ssize_t length = 0;
        if (FindData(name, B_RAW_TYPE, &data, &length) != B_OK || length <= 0)
            return { };
        return { static_cast<const char*>(data), static_cast<size_t>(length) };
    };
    auto* created = std::get_if<int64_t>(find("created"));
    if (!created || GetInt32("version", 0) != 1 || GetInt32("algorithm", 0) != -7)
        return B_BAD_DATA;
    return pack({ field("credential_id"), field("user_handle"), field("private_key"), field("prf_secret"), field("large_blob"),
        GetString("user_name", ""), GetString("display_name", ""), *created,
        GetBool("hidden", false), GetBool("backup_eligible", false), GetBool("backed_up", false) }, output->bytes()) ? B_OK : B_BAD_DATA;
}

status_t BMessage::Unflatten(BMemoryIO* input)
{
    MakeEmpty();
    WinPasskey item;
    if (!unpack(input->data(), input->size(), item))
        return B_BAD_DATA;
    AddInt32("version", 1);
    AddInt32("algorithm", -7);
    AddInt64("created", item.created);
    AddString("user_name", item.user);
    AddString("display_name", item.display);
    if (item.hidden)
        AddBool("hidden", true);
    if (item.eligible)
        AddBool("backup_eligible", true);
    if (item.backedUp && item.eligible)
        AddBool("backed_up", true);
    auto addField = [&](const char* name, WinPasskeyBytes bytes) {
        if (bytes.size)
            AddData(name, B_RAW_TYPE, bytes.data, static_cast<ssize_t>(bytes.size));
    };
    addField("credential_id", item.id);
    addField("user_handle", item.handle);
    addField("private_key", item.key);
    addField("prf_secret", item.prf);
    addField("large_blob", item.blob);
    return B_OK;
}

// Only the passkey queue uses the store. Hold its registration through
// callbacks so shutdown can safely wait for the last DPAPI operation.
extern "C" __declspec(dllexport) void WKSummitSetPasskeyStore(const WinPasskeyStore* registration)
{
    std::lock_guard lock(storeLock);
    store = registration ? *registration : WinPasskeyStore { };
}

status_t BKeyStore::GetNextKey(const char*, int, int, uint32_t& cookie, BKey& key)
{
    if (!m_listed || !cookie) {
        m_listed = true;
        m_keys.clear();
        auto emit = [](void* context, const char* site, const char* identifier, const WinPasskey* item) {
            std::vector<uint8_t> bytes;
            if (!pack(*item, bytes))
                return false;
            auto& keys = static_cast<BKeyStore*>(context)->m_keys;
            keys.emplace_back(B_KEY_PURPOSE_WEB, site, identifier, bytes.data(), bytes.size());
            SecureZeroMemory(bytes.data(), bytes.size());
            return true;
        };
        std::lock_guard lock(storeLock);
        m_listStatus = store.list && store.list(store.context, emit, this) ? B_OK : B_NOT_ALLOWED;
    }
    if (m_listStatus != B_OK)
        return m_listStatus;
    if (cookie >= m_keys.size())
        return B_ENTRY_NOT_FOUND;
    key = m_keys[cookie++];
    return B_OK;
}

status_t BKeyStore::AddKey(const char*, const BKey& key)
{
    WinPasskey item;
    if (!unpack(key.Data(), key.DataLength(), item))
        return B_BAD_DATA;
    std::lock_guard lock(storeLock);
    m_listed = false;
    return store.add && store.add(store.context, key.Identifier(), key.SecondaryIdentifier(), &item) ? B_OK : B_NOT_ALLOWED;
}

status_t BKeyStore::RemoveKey(const char*, const BKey& key)
{
    std::lock_guard lock(storeLock);
    m_listed = false;
    return store.remove && store.remove(store.context, key.Identifier(), key.SecondaryIdentifier()) ? B_OK : B_NOT_ALLOWED;
}

namespace WebKit {

namespace {

// Page registration and prompts run on WebKit's UI thread.
struct PageEntry {
    PasskeyViewWPE view;
    WinPasskeyPrompt prompt;
    void* context;
    bool verifiesUsers;
};

auto& pages()
{
    static NeverDestroyed<std::map<uint64_t, PageEntry>> entries;
    return entries.get();
}

} // namespace

extern "C" __declspec(dllexport) void WKSummitBindPasskeys(WKPageRef page, WinPasskeyPrompt prompt, void* context, bool verifiesUsers)
{
    auto id = toImpl(page)->identifier().toUInt64();
    if (prompt)
        pages()[id] = { { id }, prompt, context, verifiesUsers };
    else
        pages().erase(id);
}

extern "C" __declspec(dllexport) void WKSummitAnswerPasskey(uint64_t id, int32_t choice, bool verified)
{
    answerPasskeyRequestHaiku(id, choice, verified);
}

PasskeyViewWPE* passkeyViewWPE(WebPageProxy* page)
{
    if (!page)
        return nullptr;
    auto found = pages().find(page->identifier().toUInt64());
    return found != pages().end() ? &found->second.view : nullptr;
}

bool PasskeyViewWPE::takesPasskeyRequests() const
{
    return pages().contains(pageIdentifier);
}

bool PasskeyViewWPE::verifiesPasskeyUsers() const
{
    auto found = pages().find(pageIdentifier);
    return found != pages().end() && found->second.verifiesUsers;
}

bool PasskeyViewWPE::sendPasskeyRequest(const BMessage& message)
{
    auto found = pages().find(pageIdentifier);
    if (found == pages().end())
        return false;
    if (message.what != B_WEBKIT_PASSKEY_REQUESTED)
        return true;
    auto* id = std::get_if<uint64_t>(message.find("identifier"));
    if (!id)
        return false;
    std::vector<const char*> names;
    for (auto& [field, value] : message.m_fields) {
        if (field == "account_name" && std::holds_alternative<std::string>(value))
            names.push_back(std::get<std::string>(value).c_str());
    }
    WinPasskeyRequest request { *id, message.GetString("rp_id", ""), message.GetString("origin", ""),
        message.GetString("top_origin", ""), message.GetString("user_name", ""),
        message.GetBool("withdrawn", false), message.GetBool("create", false), message.GetBool("conditional", false),
        message.GetBool("replaces", false), message.GetBool("exists", false), names.data(), names.size() };
    found->second.prompt(found->second.context, &request);
    return true;
}

void PasskeyViewWPE::notifyWebAuthnUnhandled(bool)
{
}

void fetchWellKnownWPE(WebPageProxy&, const std::string&, const std::string&,
    CompletionHandler<void(long, std::string&&, std::vector<uint8_t>&&, std::string&&)>&& completion)
{
    // A different relying party must never be accepted without a verified list.
    completion(0, { }, { }, "Related origins are unavailable.");
}

} // namespace WebKit

#endif
