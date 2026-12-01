/*
 * Copyright (C) 2026 Summit contributors
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 */

#pragma once

namespace MainThreadPlacement {

// Keeps the calling thread (a web process's WebKit main thread) on the SoC's
// fastest cores while the process shows a page and Summit is in front. See
// MainThreadPlacement.cpp.
void start();

} // namespace MainThreadPlacement
