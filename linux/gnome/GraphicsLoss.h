#pragma once

namespace summit::gnome {

// GTK draws the windows with Vulkan where it can. When the graphics device is
// lost, as after a reset of the graphics card, it only writes a warning, and
// every window stands still for good. This has the windows drawn with OpenGL
// from then on; tabs and pages stay as they are. Call it before the
// application is made: GLib takes one log writer per process.
void WatchGraphicsLoss();

} // namespace summit::gnome
