#pragma once

#include <Errors.h>
#include <Messenger.h>
#include <SupportDefs.h>
#include <View.h>

// The computer's fingerprint reader, through air/OS's fingerprint_server
// (the Haiku fork's headers/os/app/Fingerprint.h and
// docs/airos/FINGERPRINT.md). It is spoken to only with messages: there is
// nothing to link, and where there is no such server (stock Haiku) the
// messenger is invalid and Summit does without. The values below are that
// header's, copied so that Summit builds with SDKs that lack it.
namespace summit::fingerprint {
// Available(), as last learnt: the first call waits for it, later ones
// answer at once (and ask again on a thread now and then).
bool KnownAvailable();
constexpr const char* kServerSignature = "application/x-vnd.Haiku-fingerprint_server";

// Requests, and what the server sends.
constexpr uint32 kGetStatus = 'fpGS';
constexpr uint32 kVerify = 'fpVF';
constexpr uint32 kCancel = 'fpCN';
constexpr uint32 kEvent = 'fpEV';

// "event" of kEvent.
enum : int32 {
    kPlaceFinger = 1, kFingerDown, kFingerUp, kCaptured, kEnrollProgress, kRetry, kNotRecognized, kDone
};
// "retry" of kRetry.
enum : int32 { kRetryGeneral = 0, kRetrySamePlace, kRetryRemoveFinger };
// "flags" of kVerify: the application tells the user to touch the reader.
constexpr int32 kNoPrompt = 0x0001;

// Results ("status" of kDone).
constexpr status_t kNoReader = B_ERRORS_END + 0x4600;
constexpr status_t kNoPrints = kNoReader + 1;
constexpr status_t kNoMatch = kNoReader + 2;
constexpr status_t kReaderError = kNoReader + 5;

// Whether a reader is there with a finger enrolled, so that it can tell
// that it is the user. Asked of the server (which answers without the
// reader), with a short timeout; false where there is no server, and with
// SUMMIT_PASSKEY_FINGERPRINT=0.
bool Available();

// Starts a verification: its events (kEvent, with "request") go to target,
// the last one kDone with "status". prompt: the server shows its own window
// (with reason: "Summit wants to <reason>."); otherwise the caller shows
// what is going on. Returns the request (0 or more), or an error.
int32 Verify(BMessenger target, const char* reason, bool prompt, bigtime_t timeout);

// Ends a verification with B_CANCELED (a negative request is ignored).
void Cancel(int32 request);

// Whether an event came from the server (its team), and not from another
// application that guessed a request number.
bool FromServer(const BMessage& message);

// The fingerprint glyph (the server's and its window's): grey when idle, in
// the highlight colour while waiting for a finger, with a glow while one
// is on the reader, green when it matched, red when it did not.
class Glyph final : public BView {
public:
    enum class State { Idle, Waiting, FingerDown, Matched, Failed };
    explicit Glyph(float size);
    void SetState(State state);
    void Draw(BRect updateRect) override;
    BSize MinSize() override { return BSize(fSize, fSize); }
    BSize MaxSize() override { return BSize(fSize, fSize); }
    BSize PreferredSize() override { return BSize(fSize, fSize); }

private:
    float fSize;
    State fState = State::Idle;
};
}
