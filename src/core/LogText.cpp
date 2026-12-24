#include "LogText.h"

#include <cstdlib>
#include <string_view>

namespace summit::log {

bool Names()
{
    static const bool names = [] {
        const char* value = std::getenv("SUMMIT_LOG_NAMES");
        return value && std::string_view(value) == "1";
    }();
    return names;
}

} // namespace summit::log
