#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

// Since Last Visit (docs/since-last-visit.md): the remembered pages of the
// open profile, in since-last-visit/ beside its profile.json. SummitCoreJni
// opens them with the profile; clearing history and Forget This Site
// forget them as well.
namespace summit::android {
void OpenSinceLastVisit(const std::filesystem::path& profileDirectory, bool enabled, int keepDays);
// since: seconds since the epoch; 0 forgets every page.
void ForgetSinceLastVisit(int64_t since);
void ForgetSinceLastVisitBetween(int64_t since, int64_t until);
void ForgetSinceLastVisitSite(const std::string& site);
}
