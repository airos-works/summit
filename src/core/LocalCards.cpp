#include "LocalCards.h"

#include "AutoFill.h"
#include "SyncVault.h"

#include <openssl/crypto.h>
#include <algorithm>
#include <fstream>
#include <set>

namespace summit {
namespace {
constexpr size_t kMaxFile = 1024 * 1024, kMaxCards = 200;
using nlohmann::json;

bool Valid(const AutoFillCard& card)
{
    return !card.id.empty() && card.id.size() <= 64 && CardNumberDigits(card.number) == card.number && !card.number.empty()
        && card.name.size() <= 400 && card.name.find('\0') == card.name.npos && card.month >= 0 && card.month <= 12
        && (!card.year || (card.year >= 2000 && card.year < 2100));
}
}

void WipeCards(std::vector<AutoFillCard>& cards)
{
    for (auto& card : cards) sync::Erase(card.number);
    cards.clear();
}

CardNews CompareCard(const std::vector<AutoFillCard>& saved, AutoFillCard& sent)
{
    for (const auto& known : saved) {
        if (known.number != sent.number) continue;
        if ((sent.name.empty() || known.name == sent.name) && (!sent.month || known.month == sent.month) && (!sent.year || known.year == sent.year))
            return CardNews::None;
        sent.id = known.id;
        if (sent.name.empty()) sent.name = known.name;
        if (!sent.month) sent.month = known.month;
        if (!sent.year) sent.year = known.year;
        return CardNews::Update;
    }
    return CardNews::New;
}

LocalCards::LocalCards(std::filesystem::path path, sync::LocalSignIns::Protect protect)
    : fPath(std::move(path)), fProtect(std::move(protect)) { }

bool LocalCards::Load(std::vector<AutoFillCard>& cards, Problem* problem)
{
    if (problem) *problem = Problem::Reading;
    try {
        // Gone while Summit runs: nothing is written over what comes back.
        if (!std::filesystem::exists(fPath)) return !fOpened;
        std::ifstream file(fPath, std::ios::binary | std::ios::ate);
        const auto size = file.tellg();
        if (!file || size <= 0 || static_cast<size_t>(size) > kMaxFile) return false;
        std::string bytes(static_cast<size_t>(size), '\0'), clear;
        if (!file.seekg(0).read(bytes.data(), size)) return false;
        if (problem) *problem = Problem::Opening;
        if (!fProtect(false, bytes, clear) || clear.size() > kMaxFile) return false;
        auto doc = json::from_cbor(clear, true, false);
        sync::Erase(clear);
        if (doc.at("version") != 1 || doc.at("cards").size() > kMaxCards) return false;
        std::set<std::string> ids;
        for (const auto& row : doc.at("cards")) {
            AutoFillCard card;
            card.id = row.at("id");
            card.name = row.at("name");
            card.number = row.at("number");
            card.month = row.at("month");
            card.year = row.at("year");
            if (!Valid(card) || !ids.insert(card.id).second) {
                WipeCards(cards);
                return false;
            }
            cards.push_back(std::move(card));
        }
        fOpened = true;
        if (problem) *problem = Problem::None;
        return true;
    } catch (...) {
        WipeCards(cards);
        return false;
    }
}

bool LocalCards::Write(const std::vector<AutoFillCard>& cards)
{
    try {
        json rows = json::array();
        for (const auto& card : cards) {
            if (!Valid(card)) return false;
            rows.push_back({{"id", card.id}, {"name", card.name}, {"number", card.number}, {"month", card.month}, {"year", card.year}});
        }
        auto clear = json::to_cbor(json{{"version", 1}, {"cards", std::move(rows)}});
        std::string sealed;
        const bool ok = cards.size() <= kMaxCards && fProtect(true, {reinterpret_cast<const char*>(clear.data()), clear.size()}, sealed);
        OPENSSL_cleanse(clear.data(), clear.size());
        if (!ok || sealed.empty() || sealed.size() > kMaxFile) return false;
        WriteProfileFile(fPath, sealed);
        fOpened = true;
        return true;
    } catch (...) {
        return false;
    }
}

bool LocalCards::List(std::vector<AutoFillCard>& cards)
{
    std::lock_guard lock(fMutex);
    cards.clear();
    return Load(cards);
}

bool LocalCards::Save(AutoFillCard card)
{
    std::lock_guard lock(fMutex);
    std::vector<AutoFillCard> cards;
    if (card.id.empty()) card.id = autofill::NewID();
    bool ok = Valid(card) && Load(cards);
    if (ok) {
        std::erase_if(cards, [&](auto& old) {
            if (old.id != card.id && old.number != card.number) return false;
            sync::Erase(old.number);
            return true;
        });
        cards.push_back(card);
        ok = Write(cards);
    }
    sync::Erase(card.number);
    WipeCards(cards);
    return ok;
}

bool LocalCards::Remove(const std::string& id)
{
    std::lock_guard lock(fMutex);
    std::vector<AutoFillCard> cards;
    const bool ok = Load(cards) && std::erase_if(cards, [&](auto& card) {
        if (card.id != id) return false;
        sync::Erase(card.number);
        return true;
    }) && Write(cards);
    WipeCards(cards);
    return ok;
}

bool LocalCards::Unopenable()
{
    std::lock_guard lock(fMutex);
    std::vector<AutoFillCard> cards;
    Problem problem = Problem::None;
    const bool opened = Load(cards, &problem);
    WipeCards(cards);
    return !opened && problem == Problem::Opening;
}

std::filesystem::path LocalCards::SetAside()
{
    if (!Unopenable()) return {};
    std::lock_guard lock(fMutex);
    const auto kept = sync::KeepAside(fPath);
    if (!kept.empty()) fOpened = false;
    return kept;
}
}
