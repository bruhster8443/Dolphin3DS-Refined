// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Dolphin3DS/UI/Canvas.h"

// The pictures in resources/ui-art.bin.
namespace Dolphin3DS::UI
{
// In the file's order.
enum class Art
{
  Logo,
  GameCube,
  Wii,
  GameCubeController,
  WiiRemote,
};

Image LoadArt(Art art);
void DrawArt(Canvas& canvas, Art art, int center_x, int center_y);
// The top of the picture is on the left.
void DrawArtSideways(Canvas& canvas, Art art, int center_x, int center_y);
}  // namespace Dolphin3DS::UI
