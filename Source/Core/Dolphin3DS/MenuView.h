// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// The bottom screen menu shown when no game is running: the game list and the settings.
// Layout, drawing and input handling only, without libctru, so that it can be tried on a PC.
namespace Dolphin3DS
{
class MenuView
{
public:
  static constexpr int WIDTH = 320;
  static constexpr int HEIGHT = 240;
  static constexpr int NUM_TABS = 3;

  struct Game
  {
    std::string title;
    std::string platform;
  };

  struct Input
  {
    bool up = false;
    bool down = false;
    bool accept = false;     // A
    bool back = false;       // B
    bool rescan = false;     // X
    bool prev_tab = false;   // L
    bool next_tab = false;   // R
    bool open_settings = false;  // SELECT
    bool touching = false;
    int x = 0;
    int y = 0;
  };

  enum class Action
  {
    None,
    Play,           // the game at Cursor()
    Rescan,
    ChangeSetting,  // Choice(Tab()) has a new value
  };

  void SetGames(std::vector<Game> games, std::string games_dir);
  void SetChoice(int tab, int choice) { m_choices[tab] = choice; }
  int Choice(int tab) const { return m_choices[tab]; }
  int Tab() const { return m_tab; }
  int Cursor() const { return m_cursor; }
  // Forgets a touch in progress, and waits for the screen to be let go.
  void ResetTouch() { m_wait_for_release = true; }

  // Call once per frame. NeedsRedraw() tells whether anything on the screen changed.
  Action Update(const Input& input);
  bool NeedsRedraw() const { return m_dirty; }
  // font: 256 glyphs of 8x8 pixels, one byte per row, leftmost pixel in the top bit.
  // Returns WIDTH * HEIGHT pixels as 0xRRGGBB, row by row from the top.
  const std::vector<std::uint32_t>& Draw(const std::uint8_t* font);

private:
  void MoveCursor(int delta);
  void ScrollToCursor();
  Action Tap(int x, int y);
  Action Select(int row);

  void Fill(int x, int y, int w, int h, std::uint32_t color);
  void Box(int x, int y, int w, int h, std::uint32_t fill);
  void Text(int x, int y, const std::string& text, int max_chars, std::uint32_t color = 0);
  void Gear(int cx, int cy);

  std::vector<Game> m_games;
  std::string m_games_dir;
  int m_cursor = 0;
  int m_first = 0;  // first game on the screen

  bool m_in_settings = false;
  int m_tab = 0;
  int m_row = 0;
  std::array<int, NUM_TABS> m_choices{};

  bool m_wait_for_release = false;
  bool m_was_touching = false;
  bool m_dragged = false;
  int m_start_x = 0;
  int m_start_y = 0;
  int m_last_x = 0;
  int m_last_y = 0;
  int m_drag_y = 0;

  bool m_dirty = true;
  std::vector<std::uint32_t> m_pixels = std::vector<std::uint32_t>(WIDTH * HEIGHT);
  const std::uint8_t* m_font = nullptr;
};
}  // namespace Dolphin3DS
