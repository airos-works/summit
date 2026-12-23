#pragma once

namespace summit::desktop {

// NVIDIA's driver crashes GTK and Qt while they start when the card has no channels left (#755). Call first in main(),
// before anything draws. A crash in the first seconds then starts Summit once more, and that start asks the driver for a
// context in a process of its own: if it gets none that works, everything draws with Mesa's software renderer.
// An ordinary start does no more than look for the driver. Nothing is remembered: the next start is an ordinary one.
void GuardStart(int argc, char** argv);

} // namespace summit::desktop
