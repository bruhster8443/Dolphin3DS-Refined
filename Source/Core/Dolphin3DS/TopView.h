// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The top screen while the menu is up: the details and the box art of the highlighted game.
// Layout and drawing only, without libctru, so that it can be tried on a PC.
namespace Dolphin3DS
{
class TopView
{
public:
  static constexpr int WIDTH = 400;
  static constexpr int HEIGHT = 240;
  // The largest picture that fits into the box for the art.
  static constexpr int ART_WIDTH = 192;
  static constexpr int ART_HEIGHT = 164;

  struct Game
  {
    std::string title;
    std::string platform;  // as in the game list
    std::string region;    // may be empty
    std::string game_id;   // may be empty
  };

  // "GameCube - USA" and the like, from the platform of the game list and the region.
  static std::string ConsoleLine(const std::string& platform, const std::string& region);
  // Gives the memory back until the next Draw(), which shows the game without art.
  void Release()
  {
    m_art = {};
    m_pixels = {};
  }

  // Shows this game, without art until SetArt(). Pass an empty title when there is none.
  void SetGame(Game game);
  // rgba: width * height pixels, four bytes each. Scaled to fit, keeping its shape.
  void SetArt(const std::uint8_t* rgba, int width, int height);

  bool NeedsRedraw() const { return m_dirty; }
  void Invalidate() { m_dirty = true; }
  // font: 256 glyphs of 8x8 pixels, one byte per row, leftmost pixel in the top bit.
  // Returns WIDTH * HEIGHT pixels as 0xRRGGBB, row by row from the top.
  const std::vector<std::uint32_t>& Draw(const std::uint8_t* font);

private:
  void Fill(int x, int y, int w, int h, std::uint32_t color);
  void RoundBox(int x, int y, int w, int h, int radius, std::uint32_t fill);
  void Text(int x, int y, const std::string& text, const std::uint8_t* font);

  Game m_game;
  std::vector<std::uint32_t> m_art;  // already scaled
  int m_art_width = 0;
  int m_art_height = 0;
  bool m_dirty = true;
  std::vector<std::uint32_t> m_pixels = std::vector<std::uint32_t>(WIDTH * HEIGHT);
};
}  // namespace Dolphin3DS
