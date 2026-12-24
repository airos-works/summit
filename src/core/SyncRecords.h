#pragma once
#include "CloudSync.h"
#include "FormHistory.h"
#include "Profile.h"
#include <nlohmann/json.hpp>
#include <map>

namespace summit::sync {
using Json = nlohmann::json;

struct Snapshot {
    Profile profile;
    std::vector<FormHistoryEntry> forms;
    Secrets secrets;
    TabInput tabs;
};

// A profile's numeric bookmark identifiers are local to its extensions.
// This mapping makes them stable across edits without trusting other
// devices' numbering. Baseline hashes distinguish absent from deleted.
struct Checkpoint {
    std::map<std::string, std::string> baseline;
    std::map<int64_t, std::string> bookmarkIDs;
    std::map<std::string, uint64_t> seen;
    uint32_t initialized = 0;
};
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Checkpoint, baseline, bookmarkIDs, seen, initialized)

// A device writes one immutable snapshot of the merged records at a
// time. Concurrent snapshots may coexist. The next sync can compact them
// after verifying that the new file incorporates all their revisions.
struct Record {
    uint64_t clock = 0;
    std::string device;
    Json value; // null is a deletion
};
struct Archive {
    std::map<std::string, Record> rows;
    std::map<std::string, uint64_t> seen;
    uint64_t clock = 0;
    size_t heads = 0;
    // Additional live revisions of a row. Never overwrite a version's
    // value with synthesized data while other snapshots can still cite it.
    std::map<std::string, std::vector<Record>> concurrent;
    void Include(const Json& document, const std::string& name);
    void CheckContinuity(const Checkpoint&) const;
    std::string Name(const std::string& device) const;
    Json Encode() const;
};

// A decision applies to this exact local and remote pair on the next
// attempt. The fingerprint is never sent to a UI or persisted.
struct PasswordConflict {
    std::string fingerprint, label;
    bool hasSingleAlternative = false;
};
using PasswordChoices = std::map<std::string, bool>; // true keeps this device's version

struct MergeResult {
    Snapshot snapshot;
    Checkpoint next;
    // Retain the identifiers of outbound additions even if applying the
    // incoming profile fails. Never reserve an imported numeric ID early.
    std::map<int64_t, std::string> outgoingIDs;
    uint32_t changed = 0;
    size_t sent = 0, received = 0, conflicts = 0;
    TabOutput tabs;
};
// This device's copy of these categories began anew since the last sync: its
// file was lost, damaged or put back from an older copy. What it lacks was
// not deleted here, and what differs is not newer. Call before Merge, which
// then joins the two sides as at a first connection.
void StartAgain(Checkpoint&, const Archive&, const Snapshot&, uint32_t categories);
// Whether both were made of the same records of these categories.
bool SameRecords(const Checkpoint&, const Checkpoint&, uint32_t categories);
MergeResult Merge(Archive&, const Checkpoint&, const Snapshot&, uint32_t categories, const std::string& device, const PasswordChoices& choices = {});
// Verify only the data being changed. Session state and unselected local
// changes (including new visits while syncing bookmarks) are untouched.
bool Apply(Profile& live, const Profile& expected, Profile& replacement, uint32_t changed);
bool WebsiteOrigin(const std::string& origin);

// Open tabs and sent tabs (SyncTabs.cpp). Their records are
//   s/openTabs/<device>          the device's list, written only by it
//   s/sentTabs/<sender>-<slot>   one waiting tab, deleted by who gets it
// under the settings' prefix: versions of Summit without them carry an
// unknown setting along without applying or deleting it, while a new prefix
// would make them refuse the vault.
bool TabRecord(std::string_view id);
// chosen: Tabs is among the synced categories. writing: this sync uploads
// for another reason anyway.
void MergeTabs(Archive&, const TabInput&, bool chosen, const std::string& device, bool writing,
    const std::function<void(const std::string& id, const Json& value)>& publish, TabOutput&);
void to_json(Json&, const SyncedTab&);
void to_json(Json&, const SentTab&);
void from_json(const Json&, SentTab&);
void to_json(Json&, const DeviceTabs&);
void from_json(const Json&, DeviceTabs&);
bool ValidPasskey(const Passkey&);
}
