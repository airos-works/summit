/**
 * Copyright (C) 2026 Igalia S.L.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#pragma once

#include <glib-object.h>
#include <wpe/wpe-platform.h>

G_BEGIN_DECLS

#define WPE_TYPE_SCREEN_ANDROID (wpe_screen_android_get_type())
G_DECLARE_FINAL_TYPE(WPEScreenAndroid, wpe_screen_android, WPE, SCREEN_ANDROID, WPEScreen)

WPEScreen* wpe_screen_android_new(guint32 id);

// The frame rate that the views on the screen ask for while they animate (millihertz; 0: the refresh rate): the
// display's highest at its size, so that a display that runs at 60 Hz when nothing moves goes to 90 or 120 Hz.
void wpe_screen_android_set_preferred_frame_rate(WPEScreen*, guint32 frameRateMilliHz);
guint32 wpe_screen_android_get_preferred_frame_rate(WPEScreen*);

G_END_DECLS
