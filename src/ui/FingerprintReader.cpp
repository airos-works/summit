#include "FingerprintReader.h"

#include <InterfaceDefs.h>
#include <OS.h>
#include <algorithm>
#include <Message.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <thread>

#if __has_include(<Fingerprint.h>)
#include <Fingerprint.h>
// The copies in FingerprintReader.h must stay the system's.
static_assert(summit::fingerprint::kVerify == B_FINGERPRINT_VERIFY);
static_assert(summit::fingerprint::kEvent == B_FINGERPRINT_EVENT);
static_assert(summit::fingerprint::kDone == B_FINGERPRINT_DONE);
static_assert(summit::fingerprint::kNotRecognized == B_FINGERPRINT_NOT_RECOGNIZED);
static_assert(summit::fingerprint::kRetryRemoveFinger == B_FINGERPRINT_RETRY_REMOVE_FINGER);
static_assert(summit::fingerprint::kNoPrompt == B_FINGERPRINT_NO_PROMPT);
static_assert(summit::fingerprint::kNoMatch == B_FINGERPRINT_NO_MATCH);
static_assert(summit::fingerprint::kReaderError == B_FINGERPRINT_READER_ERROR);
#endif

namespace summit::fingerprint {
bool KnownAvailable()
{
    // The first answer is waited for (the server answers at once, and
    // without a server there is nothing to ask); later ones are refreshed
    // on a thread at most every 30 s (a finger enrolled meanwhile).
    static std::atomic<bool> known { Available() }, asking { false };
    static std::atomic<bigtime_t> asked { system_time() };
    if (system_time() - asked > 30000000 && !asking.exchange(true)) {
        asked = system_time();
        std::thread([] { known = Available(); asking = false; }).detach();
    }
    return known;
}

bool Available()
{
    if (const char* setting = std::getenv("SUMMIT_PASSKEY_FINGERPRINT"); setting && std::strcmp(setting, "0") == 0) return false;
    BMessenger server(kServerSignature);
    if (!server.IsValid()) return false;
    BMessage request(kGetStatus), reply;
    // The server answers from what it knows; it may have to start first.
    if (server.SendMessage(&request, &reply, 500000, 2000000) != B_OK) return false;
    return reply.GetInt32("status", B_ERROR) == B_OK && reply.GetBool("available", false) && reply.GetInt32("enrolled", 0) > 0;
}

int32 Verify(BMessenger target, const char* reason, bool prompt, bigtime_t timeout)
{
    BMessenger server(kServerSignature);
    if (!server.IsValid()) return kNoReader;
    BMessage request(kVerify), reply;
    request.AddMessenger("target", target);
    if (reason && reason[0]) request.AddString("reason", reason);
    request.AddInt32("flags", prompt ? 0 : kNoPrompt);
    if (timeout > 0) request.AddInt64("timeout", timeout);
    if (const status_t status = server.SendMessage(&request, &reply, 500000, 2000000); status != B_OK) return status;
    const status_t status = reply.GetInt32("status", B_ERROR);
    if (status != B_OK) return status;
    return reply.GetInt32("request", B_ERROR);
}

void Cancel(int32 request)
{
    if (request < 0) return;
    BMessage cancel(kCancel);
    cancel.AddInt32("request", request);
    BMessenger(kServerSignature).SendMessage(&cancel);
}

bool FromServer(const BMessage& message)
{
    const team_id team = BMessenger(kServerSignature).Team();
    return team >= 0 && message.ReturnAddress().Team() == team;
}

namespace {
// In units of a 48-wide icon: inverted U ridges around the centre, as the
// fingerprint_server's icon draws them.
struct Ridge {
    float rx, ry, leftLeg, rightLeg;
};
constexpr Ridge kRidges[] = {
    {2.0f, 2.5f, 11.0f, 3.0f}, {6.5f, 7.0f, 7.0f, 13.0f}, {11.0f, 11.5f, 14.0f, 8.0f}, {15.5f, 16.0f, 6.0f, 15.0f},
    {20.0f, 20.5f, 11.0f, 4.0f},
};
}

Glyph::Glyph(float size) : BView("fingerprint", B_WILL_DRAW | B_FULL_UPDATE_ON_RESIZE), fSize(size)
{
    SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
}

void Glyph::SetState(State state)
{
    if (state == fState) return;
    fState = state;
    Invalidate();
}

void Glyph::Draw(BRect)
{
    const BRect bounds = Bounds();
    const float scale = std::min(bounds.Width(), bounds.Height()) / 48.0f;
    const BPoint center(bounds.left + bounds.Width() / 2, bounds.top + bounds.Height() / 2 + 2.75f * scale);
    rgb_color color;
    switch (fState) {
        case State::Waiting:
        case State::FingerDown: color = ui_color(B_CONTROL_HIGHLIGHT_COLOR); break;
        case State::Matched: color = ui_color(B_SUCCESS_COLOR); break;
        case State::Failed: color = ui_color(B_FAILURE_COLOR); break;
        default: color = tint_color(ui_color(B_PANEL_TEXT_COLOR), B_LIGHTEN_1_TINT); break;
    }
    SetDrawingMode(B_OP_ALPHA);
    SetBlendingMode(B_PIXEL_ALPHA, B_ALPHA_OVERLAY);
    SetLineMode(B_ROUND_CAP, B_ROUND_JOIN);
    SetPenSize(std::max(1.5f, 2.6f * scale));
    if (fState == State::FingerDown) {
        rgb_color glow = color;
        glow.alpha = 50;
        SetHighColor(glow);
        FillEllipse(center - BPoint(0, 2.75f * scale), 23 * scale, 23 * scale);
    }
    SetHighColor(color);
    for (const Ridge& ridge : kRidges) {
        const float rx = ridge.rx * scale, ry = ridge.ry * scale;
        StrokeArc(center, rx, ry, 0, 180);
        StrokeLine(center + BPoint(-rx, 0), center + BPoint(-rx, ridge.leftLeg * scale));
        StrokeLine(center + BPoint(rx, 0), center + BPoint(rx, ridge.rightLeg * scale));
    }
}
}
