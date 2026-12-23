// Summit for Linux: the requests Summit makes by itself (#417), as air/OS's
// Preferences › Privacy lists them ("Summit's own connections"). The list is
// air/OS's (src/core/OwnConnections.h) with what differs on Linux: the update
// check only asks GitHub (the package manager installs), there is no captive
// portal check, the system's location service answers sites' location
// requests, and the settings have their Linux places.
#pragma once

#include "core/OwnConnections.h"

#include <string_view>
#include <vector>

namespace summit::desktop {

inline const std::vector<summit::OwnConnection>& OwnConnections()
{
    static const std::vector<summit::OwnConnection> list = [] {
        std::vector<summit::OwnConnection> connections;
        for (auto connection : summit::kOwnConnections) {
            const std::string_view name = connection.id;
            if (name == "captive-portal")
                continue;
            if (name == "updates") {
                connection.destination = "api.github.com (the release's page opens only when you choose Download)";
                connection.when = "2 to 60 minutes after starting if due, then once a day for packaged builds";
                connection.control = "General › \"Check for updates\"";
            } else if (name == "site-warnings") {
                connection.control = "Privacy › \"Warn about fraudulent and malicious websites\"";
            } else if (name == "filter-lists") {
                connection.control = "Privacy › \"Block trackers and ads\"";
            } else if (name == "location") {
                connection.destination = "nowhere from Summit itself: the system's location service (GeoClue) "
                                         "answers, with its own provider";
                connection.control = "the system's location settings, and Site Permissions › Location";
                connection.switchable = false;
            } else if (name == "feeds") {
                connection.control = "Unfollow the feed (Show Feeds in the menu)";
            } else if (name == "tor") {
                connection.when = "only while a Tor window is open";
            }
            connections.push_back(connection);
        }
        return connections;
    }();
    return list;
}

} // namespace summit::desktop
