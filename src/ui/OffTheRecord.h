#pragma once
// Off-the-record visits (#345, Request-OTR; docs/off-the-record.md). A tab of
// a normal window visits one site in a session of its own: a private
// BWebKitContext the application makes for the visit (as for private
// windows), whose cookies, storage and cache live in memory only and go with
// the visit, and whose pages nothing in Summit records. The engine keeps the
// visit's pages on its site ("request-otr" policy, BWebKitContext.h): a page
// of another site is handed back (B_WEBKIT_REQUEST_OFF_THE_RECORD "leave") and
// loaded in the window's own session.
#include <SupportDefs.h>
#include <memory>
#include <string>
#include <vector>

class BWebKitContext;

namespace summit {

// Window to application: make a visit's session. "window" (messenger), "tab"
// (int64), "url", "site".
constexpr uint32 kOffTheRecordRequest = 'otrq';
// Application to window: "tab", "url", "site", "token" (uint64; 0 when the
// session could not be made).
constexpr uint32 kOffTheRecordReady = 'otrr';
// To the application: "token": the visit ended (its last tab left the site or
// closed); its context goes, with its cookies, storage and cache.
constexpr uint32 kOffTheRecordEnded = 'otre';

// To a window: the prompt's buttons ("tab"); Reload Off the Record ("tab",
// the active one when absent); End Off-the-Record Visit ("tab"); the address
// field's indicator, which opens its menu.
constexpr uint32 kOffTheRecordVisit = 'otrv';
constexpr uint32 kOffTheRecordNormally = 'otrn';
constexpr uint32 kReloadOffTheRecord = 'otrl';
constexpr uint32 kEndOffTheRecord = 'otrx';
constexpr uint32 kOffTheRecordIndicator = 'otri';

// The visits' contexts, by token: the application adds and removes them, the
// windows take theirs. Any thread.
void AddOffTheRecordContext(uint64 token, std::shared_ptr<BWebKitContext> context);
std::shared_ptr<BWebKitContext> FindOffTheRecordContext(uint64 token);
void RemoveOffTheRecordContext(uint64 token);
// Whether the site of url asks before a visit whether to go off the record:
// the engine's "request-otr" site policy of the ordinary windows, known here
// too, for a question before the engine has the address. Any thread.
bool AsksForOffTheRecord(const std::string& url);
void SetAsksForOffTheRecord(const std::vector<std::string>& hosts, bool asks);

// One visit, held by its tabs; the last one to let go ends it.
struct OffTheRecordVisit {
    uint64 token = 0;
    std::shared_ptr<BWebKitContext> context;
    // The registrable domain (or host) the visit keeps to.
    std::string site;
    OffTheRecordVisit(uint64 token, std::shared_ptr<BWebKitContext> context, std::string site);
    ~OffTheRecordVisit();
    OffTheRecordVisit(const OffTheRecordVisit&) = delete;
    OffTheRecordVisit& operator=(const OffTheRecordVisit&) = delete;
};

}
