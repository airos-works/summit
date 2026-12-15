#pragma once
#include <array>
#include <stdexcept>
#include <string>
#include <string_view>

namespace summit::sync {
// Only messages written by Summit may reach the status view. Provider and
// JSON exceptions can contain secrets.
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };

void Erase(std::string& value);
std::string RandomBytes(size_t size);
std::string Hex(std::string_view bytes);
std::string Hash(std::string_view bytes);
bool IsHex(std::string_view text, size_t length);
std::string VaultID(std::string_view user);

// Version 1 fixes the algorithm and costs. The cloud cannot supply KDF
// parameters. Device state uses a different salt and domain from the drive.
class VaultKey {
public:
    VaultKey() = default;
    ~VaultKey();
    VaultKey(const VaultKey&) = delete;
    VaultKey& operator=(const VaultKey&) = delete;

    void Derive(std::string_view password, std::string_view vault, std::string_view salt, bool local);
    std::string Seal(std::string_view name, std::string_view data) const;
    std::string Open(std::string_view name, std::string_view sealed) const;
    static constexpr size_t kSaltSize = 16;

private:
    std::array<unsigned char, 32> fKey {};
    std::string fDomain;
};
}
