// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

namespace Dolphin3DS::Frontend
{
// Ends the game that's running. Any thread.
void RequestStop();
// Whether the in-game settings are up. The game gets no input then.
bool IsMenuOpen();
}  // namespace Dolphin3DS::Frontend
