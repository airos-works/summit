/* Copyright (C) 2026 Summit contributors. SPDX-License-Identifier: BSD-2-Clause */
// What Summit for Windows' window asks of a page's capture (#606) beyond the
// C API: the "Stop" of its capture notice.
#include "config.h"

#if ENABLE(MEDIA_STREAM) && USE(SUMMIT)

#include "WKAPICast.h"
#include "WebPageProxy.h"
#include <WebCore/MediaProducer.h>

using namespace WebKit;

// Ends the page's capture of the kinds given: 1 the microphone, 2 the
// camera, 4 screens and windows. The page's tracks end, as when the device
// goes away.
extern "C" WK_EXPORT void WKSummitStopMediaCapture(WKPageRef pageRef, uint32_t kinds)
{
    Ref page = *toImpl(pageRef);
    if (kinds & 1)
        page->stopMediaCapture(WebCore::MediaProducerMediaCaptureKind::Microphone);
    if (kinds & 2)
        page->stopMediaCapture(WebCore::MediaProducerMediaCaptureKind::Camera);
    if (kinds & 4) {
        page->stopMediaCapture(WebCore::MediaProducerMediaCaptureKind::Display);
        page->stopMediaCapture(WebCore::MediaProducerMediaCaptureKind::SystemAudio);
    }
}

// Whether the page records the computer's sound (#962); the C API's media
// state does not say so.
extern "C" WK_EXPORT bool WKSummitSharesComputerSound(WKPageRef pageRef)
{
    return toImpl(pageRef)->reportedMediaState().containsAny({ WebCore::MediaProducerMediaState::HasActiveSystemAudioCaptureDevice,
        WebCore::MediaProducerMediaState::HasMutedSystemAudioCaptureDevice, WebCore::MediaProducerMediaState::HasInterruptedSystemAudioCaptureDevice });
}

#endif // ENABLE(MEDIA_STREAM) && USE(SUMMIT)
