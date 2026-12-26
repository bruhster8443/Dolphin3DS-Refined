// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <string>

#include "Dolphin3DS/UI/Canvas.h"

// The top screen while the menu is up: the details and the box art of the highlighted game.
// Layout and drawing only, without libctru, so that it can be tried on a PC.
namespace Dolphin3DS
{
class TopView
{
public:
  static constexpr int WIDTH = 400;
  static constexpr int HEIGHT = 240;
  // The box for the art.
  static constexpr int ART_WIDTH = 196;
  static constexpr int ART_HEIGHT = 48;

  struct Game
  {
    std::string title;
    std::string platform;  // as in the game list
    std::string region;    // may be empty
    std::string game_id;   // may be empty
  };

  // "GameCube - USA" and the like, from the platform of the game list and the region.
  static std::string ConsoleLine(const std::string& platform, const std::string& region);
  // Shows this game, without art until SetArt(). Pass an empty title when there is none.
  void SetGame(Game game);
  // rgba: width * height pixels, four bytes each. Scaled to fit, keeping its shape.
  void SetArt(const std::uint8_t* rgba, int width, int height);

  bool NeedsRedraw() const { return m_dirty; }
  void Invalidate() { m_dirty = true; }
  // The canvas has the size of the top screen.
  void Draw(UI::Canvas& canvas);

private:
  Game m_game;
  UI::Image m_art;  // already scaled
  bool m_dirty = true;
};
}  // namespace Dolphin3DS
