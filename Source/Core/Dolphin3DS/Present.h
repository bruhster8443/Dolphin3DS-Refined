// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>

#include "Common/CommonTypes.h"
#include "Dolphin3DS/UI/Canvas.h"

// Gets frames from the software renderer onto the 3DS top screen (400x240, RGBA8).
namespace Dolphin3DS::Present
{
void Initialize();
void Shutdown();

// The picture over the whole top screen instead of 4:3 in the middle of it.
void SetStretched(bool stretched);

// Main thread: gives the top screen to the game. Until its first frame, there's a page of
// Dolphin3DS on it.
void EnterEmulationMode(const std::function<void(UI::Canvas&)>& draw_page);
// Main thread: after this, Display can draw on the top screen again.
void LeaveEmulationMode();

// Main thread: copy the newest finished frame (if any) to the top screen. Returns true if a new
// frame was shown.
bool PresentPendingFrame();

// Main thread: for drawing over the game. From TakeScreen() on, the game's pictures are put aside
// instead of going to the screen, and ShowPicture() shows the newest one with something on top, as
// often as it's called: also more often than the game has new ones. That's also how it is until
// GiveScreenBack().
void TakeScreen();
// Whether there's a picture for ShowPicture() yet: a moment after TakeScreen().
bool HasPicture();
// The pixels are the top screen's: column by column, bottom row first, 0xRRGGBBAA.
void ShowPicture(const std::function<void(u32* pixels)>& draw_over);
void GiveScreenBack();

// Frames received from the emulator since Initialize().
u32 GetFrameCount();
}  // namespace Dolphin3DS::Present
