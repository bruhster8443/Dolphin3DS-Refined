// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Common/CommonTypes.h"

// Gets frames from the software renderer onto the 3DS top screen (400x240, RGBA8).
namespace Dolphin3DS::Present
{
void Initialize();
void Shutdown();

// Main thread: switch the top screen between the text console and emulator output.
// The picture over the whole top screen instead of 4:3 in the middle of it.
void SetStretched(bool stretched);

void EnterEmulationMode();
void LeaveEmulationMode();

// Main thread: copy the newest finished frame (if any) to the top screen. Returns true if a new
// frame was shown.
bool PresentPendingFrame();

// Frames received from the emulator since Initialize().
u32 GetFrameCount();
}  // namespace Dolphin3DS::Present
