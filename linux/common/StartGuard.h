#pragma once
#include <filesystem>

namespace summit::desktop {

// NVIDIA's driver crashes GTK and Qt while they start when the card has no channels left (#755). Call first in main(),
// before anything draws. A crash in the first seconds then starts Summit once more, and that start asks the driver for a
// context in a process of its own: if it gets none that works, everything draws with Mesa's software renderer.
// A crash also ends Summit's connections before the system writes its core dump, so that the window goes at once (#845).
// An ordinary start does no more than look for the driver. Nothing is remembered: the next start is an ordinary one.
// Such a crash leaves a note for the next start's question whether to send a report (#956).
void GuardStart(int argc, char** argv);

// Each open page takes about ten of Summit's files, and a program that has used up its files ends or misbehaves. Desktops
// give a program 1024 unless it asks for more, up to the system's own limit. Other programs that Summit
// starts get the old limit back: some still use select(), which cannot take more. The engine's processes keep the new one.
void AllowManyFiles();

// Where those notes are, the same for every profile.
std::filesystem::path CrashNoteFolder();

} // namespace summit::desktop
