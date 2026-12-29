// Certificate authorities someone added to this computer (#1058), as with
// update-ca-certificates: a company's, a school's, one's own server's.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace summit::desktop {

struct LocalAuthority {
    // What to call it: its common name, else its organization.
    std::string name;
    std::string pem;
};

// The folders where the distributions keep added authorities, and the lists
// their tools make of all that the computer trusts.
struct AuthorityPlaces {
    std::vector<std::filesystem::path> folders, bundles;
    static AuthorityPlaces system();
};

// The authorities in the folders that the computer trusts now (its tool ran:
// they are in the first bundle that can be read) and that the PEM list
// `known`, Summit's own, doesn't have. The distribution's own authorities are
// not in those folders, so they never count.
std::vector<LocalAuthority> LocalAuthorities(std::string_view known, const AuthorityPlaces& = AuthorityPlaces::system());

}
