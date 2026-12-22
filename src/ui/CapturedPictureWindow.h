#pragma once
// The picture of a page (#711): what was captured, with Copy and Save. And
// the small "Capturing page…" window with Cancel while a full page is taken.
#include <Bitmap.h>
#include <Messenger.h>
#include <Window.h>
#include <memory>
#include <string>

namespace summit {

// `done` goes to `target` with "text" for the status line, once the picture
// was copied or saved. The window lives on when the browser window closes.
void ShowCapturedPicture(std::unique_ptr<BBitmap>, const std::string& fileName, BWindow* over, const BMessenger& target, uint32 done);

// Owned by the caller, who hides it with Quit() (locked). Cancel sends `cancel`
// to `owner`. It does not take the focus.
BWindow* ShowCaptureProgress(BWindow* owner, BPoint middle, uint32 cancel);

} // namespace summit
