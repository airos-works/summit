#include "core/SyncVault.h"
#include <cstdlib>
#include <iostream>

using namespace summit::sync;

#define CHECK(c) do { if (!(c)) { std::cerr << "Failed on line " << __LINE__ << ": " #c "\n"; std::exit(1); } } while (0)

static void Refused(auto op)
{
    try { op(); } catch (const Error&) { return; }
    CHECK(false);
}

int main()
{
    const auto id = VaultID("example");
    CHECK(id == "6e95d866eb43d87ba47e880b5e106de57711ccaeb2e6b8c119d9cafe9cbd38f8");
    const std::string salt = "0123456789abcdef";
    VaultKey key;
    Refused([&] { key.Seal("record", "oops"); });
    Refused([&] { VaultID(" "); });
    Refused([&] { VaultID("tab\tname"); });
    Refused([&] { key.Derive("short", id, salt, false); });
    Refused([&] { key.Derive("🔴🟠🟡🟢", id, salt, false); });
    key.Derive("test password!", id, salt, false);

    // Independent Go x/crypto/argon2.IDKey + crypto/cipher.NewGCM fixture.
    std::string vector = "0123456789ab";
    for (std::string_view hex = "9b678205cee636c4132e915649e4e780b859a317ada91a810c60e31bb3a6"; !hex.empty(); hex.remove_prefix(2))
        vector.push_back(static_cast<char>(std::stoi(std::string(hex.substr(0, 2)), nullptr, 16)));
    CHECK(key.Open("record", vector) == "first bookmark");
    std::string clear("private\0bookmark", 16);
    const auto blob = key.Seal("record", clear);
    CHECK(blob.find("private") == blob.npos);
    CHECK(key.Seal("record", clear) != blob);
    CHECK(key.Open("record", blob) == clear);
    Refused([&] { key.Open("other", blob); });
    for (size_t i = 0; i < blob.size(); ++i) {
        std::string changed = blob;
        changed[i] ^= 1;
        Refused([&] { key.Open("record", changed); });
        Refused([&] { key.Open("record", blob.substr(0, i)); });
    }
    key.Derive("test password!", id, salt, true);
    Refused([&] { key.Open("record", blob); });
    key.Derive("test password!", VaultID("other"), salt, false);
    Refused([&] { key.Open("record", blob); });
    key.Derive("test password?", id, salt, false);
    Refused([&] { key.Open("record", blob); });
    key.Derive("test password!", id, RandomBytes(16), false);
    Refused([&] { key.Open("record", blob); });
    Erase(clear);
    CHECK(clear.empty());
}
