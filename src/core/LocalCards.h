#pragma once

#include "LocalSignIns.h"
#include "PaymentCards.h"

namespace summit {
// Payment cards for AutoFill where the system has no key store for them: one
// file, sealed by the system for the signed-in user (LocalSignIns' Protect).
// Never synced, and never with the security code. Written whole and then
// exchanged; a file that cannot be read or opened is not written over.
class LocalCards final {
public:
    LocalCards(std::filesystem::path path, sync::LocalSignIns::Protect protect);
    // With their numbers: erase them after use (WipeCards).
    bool List(std::vector<AutoFillCard>&);
    // A new one (without an id), or another state of one. A card with the
    // same number is replaced.
    bool Save(AutoFillCard);
    bool Remove(const std::string& id);
    // As LocalSignIns'.
    bool Unopenable();
    std::filesystem::path SetAside();

private:
    enum class Problem { None, Reading, Opening };
    bool Load(std::vector<AutoFillCard>&, Problem* = nullptr);
    bool Write(const std::vector<AutoFillCard>&);
    std::mutex fMutex;
    std::filesystem::path fPath;
    sync::LocalSignIns::Protect fProtect;
    bool fOpened = false;
};
void WipeCards(std::vector<AutoFillCard>&);
// What a sent form says about a saved card: whether it adds something, and
// the card with what was known before.
enum class CardNews { None, New, Update };
CardNews CompareCard(const std::vector<AutoFillCard>& saved, AutoFillCard& sent);
}
