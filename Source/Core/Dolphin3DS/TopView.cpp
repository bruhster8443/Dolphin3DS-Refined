// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/TopView.h"

#include <algorithm>
#include <utility>

namespace Dolphin3DS
{
namespace
{
constexpr std::uint32_t BACKGROUND = 0x999999;
constexpr std::uint32_t PANEL = 0xCCCCCC;
constexpr std::uint32_t BLACK = 0x000000;

// The name of the app, in the top-left corner.
constexpr int NAME_X = 6;
constexpr int NAME_Y = 7;
constexpr int NAME_W = 166;
constexpr int NAME_H = 36;

// The box for the art.
constexpr int BOX_X = 25;
constexpr int BOX_Y = 52;
constexpr int BOX_W = 198;
constexpr int BOX_H = 171;

// The three lines beside it.
constexpr int TEXT_X = 248;
constexpr int TEXT_COLUMNS = 18;
constexpr int TITLE_Y = 76;
constexpr int CONSOLE_Y = 135;
constexpr int ID_Y = 192;
constexpr int LINE_H = 11;
constexpr int TITLE_LINES = 4;

// The font only has ASCII: each UTF-8 character outside it becomes one '?'.
std::string ToAscii(const std::string& text)
{
  std::string result;
  for (const char c : text)
  {
    const auto byte = static_cast<unsigned char>(c);
    if (byte >= 0x20 && byte < 0x7f)
      result += c;
    else if ((byte & 0xC0) != 0x80)
      result += '?';
  }
  return result;
}

// Breaks text into lines of at most TEXT_COLUMNS characters, between words where it can.
std::vector<std::string> Wrap(std::string text)
{
  std::vector<std::string> lines;
  while (!text.empty())
  {
    std::size_t length = text.size();
    if (length > TEXT_COLUMNS)
    {
      length = text.rfind(' ', TEXT_COLUMNS);
      if (length == std::string::npos || length == 0)
        length = TEXT_COLUMNS;
    }
    lines.push_back(text.substr(0, length));
    text.erase(0, length);
    text.erase(0, text.find_first_not_of(' '));
  }
  if (lines.size() > TITLE_LINES)
  {
    lines.resize(TITLE_LINES);
    lines.back() = lines.back().substr(0, TEXT_COLUMNS - 3) + "...";
  }
  return lines;
}

std::string ConsoleName(const std::string& platform)
{
  if (platform == "GC")
    return "GameCube";
  if (platform == "Wii")
    return "Wii";
  if (platform == "DOL")
    return "Homebrew";
  return "Unknown";
}
}  // namespace

std::string TopView::ConsoleLine(const std::string& platform, const std::string& region)
{
  const std::string console = ConsoleName(platform);
  return region.empty() ? console : console + " - " + region;
}

void TopView::SetGame(Game game)
{
  m_game = std::move(game);
  m_game.title = ToAscii(m_game.title);
  m_game.game_id = ToAscii(m_game.game_id);
  m_art.clear();
  m_dirty = true;
}

void TopView::SetArt(const std::uint8_t* rgba, int width, int height)
{
  m_art.clear();
  m_dirty = true;
  if (width <= 0 || height <= 0)
    return;
  if (width * ART_HEIGHT > height * ART_WIDTH)
  {
    m_art_width = ART_WIDTH;
    m_art_height = std::max(height * ART_WIDTH / width, 1);
  }
  else
  {
    m_art_height = ART_HEIGHT;
    m_art_width = std::max(width * ART_HEIGHT / height, 1);
  }
  m_art.resize(m_art_width * m_art_height);

  // Each pixel is the average of the source pixels that it covers, laid over the panel's colour.
  for (int y = 0; y < m_art_height; ++y)
  {
    const int top = y * height / m_art_height;
    const int bottom = std::max((y + 1) * height / m_art_height, top + 1);
    for (int x = 0; x < m_art_width; ++x)
    {
      const int left = x * width / m_art_width;
      const int right = std::max((x + 1) * width / m_art_width, left + 1);
      std::uint32_t sum[3] = {};
      for (int sy = top; sy < bottom; ++sy)
      {
        for (int sx = left; sx < right; ++sx)
        {
          const std::uint8_t* p = rgba + (std::size_t(sy) * width + sx) * 4;
          for (int i = 0; i < 3; ++i)
            sum[i] += (p[i] * p[3] + ((PANEL >> (16 - 8 * i)) & 0xff) * (255 - p[3])) / 255;
        }
      }
      const std::uint32_t count = (right - left) * (bottom - top);
      m_art[y * m_art_width + x] =
          (sum[0] / count) << 16 | (sum[1] / count) << 8 | (sum[2] / count);
    }
  }
}

void TopView::Fill(int x, int y, int w, int h, std::uint32_t color)
{
  for (int py = std::max(y, 0); py < std::min(y + h, HEIGHT); ++py)
  {
    for (int px = std::max(x, 0); px < std::min(x + w, WIDTH); ++px)
      m_pixels[py * WIDTH + px] = color;
  }
}

// A panel with a black outline and round corners.
void TopView::RoundBox(int x, int y, int w, int h, int radius, std::uint32_t fill)
{
  const auto inside = [](int px, int py, int width, int height, int r) {
    if (px < 0 || py < 0 || px >= width || py >= height)
      return false;
    // How far into a corner, in half pixels.
    const int dx = std::max({2 * r - (2 * px + 1), (2 * px + 1) - 2 * (width - r), 0});
    const int dy = std::max({2 * r - (2 * py + 1), (2 * py + 1) - 2 * (height - r), 0});
    return dx * dx + dy * dy <= 4 * r * r;
  };
  for (int py = 0; py < h; ++py)
  {
    for (int px = 0; px < w; ++px)
    {
      if (inside(px - 1, py - 1, w - 2, h - 2, std::max(radius - 1, 0)))
        Fill(x + px, y + py, 1, 1, fill);
      else if (inside(px, py, w, h, radius))
        Fill(x + px, y + py, 1, 1, BLACK);
    }
  }
}

void TopView::Text(int x, int y, const std::string& text, const std::uint8_t* font)
{
  for (const char c : text)
  {
    const std::uint8_t* glyph = font + static_cast<unsigned char>(c) * 8;
    for (int row = 0; row < 8; ++row)
    {
      for (int column = 0; column < 8; ++column)
      {
        if (glyph[row] & (0x80 >> column))
          Fill(x + column, y + row, 1, 1, BLACK);
      }
    }
    x += 8;
  }
}

const std::vector<std::uint32_t>& TopView::Draw(const std::uint8_t* font)
{
  m_pixels.resize(WIDTH * HEIGHT);
  Fill(0, 0, WIDTH, HEIGHT, BACKGROUND);

  RoundBox(NAME_X, NAME_Y, NAME_W, NAME_H, 0, PANEL);
  const std::string name = "Dolphin-3DS-Refined";
  Text(NAME_X + (NAME_W - 8 * static_cast<int>(name.size())) / 2, NAME_Y + (NAME_H - 8) / 2, name,
       font);

  RoundBox(BOX_X, BOX_Y, BOX_W, BOX_H, 9, PANEL);
  if (!m_art.empty())
  {
    const int left = BOX_X + (BOX_W - m_art_width) / 2;
    const int top = BOX_Y + (BOX_H - m_art_height) / 2;
    for (int y = 0; y < m_art_height; ++y)
    {
      for (int x = 0; x < m_art_width; ++x)
        Fill(left + x, top + y, 1, 1, m_art[y * m_art_width + x]);
    }
  }
  else
  {
    const std::string text = m_game.title.empty() ? "No games" : "No box art";
    Text(BOX_X + BOX_W / 2 - 4 * static_cast<int>(text.size()), BOX_Y + BOX_H / 2 - 4, text, font);
  }

  if (!m_game.title.empty())
  {
    // A long title takes more lines, evenly around its place.
    const std::vector<std::string> lines = Wrap(m_game.title);
    int y = TITLE_Y - (static_cast<int>(lines.size()) - 1) * LINE_H / 2;
    for (const std::string& line : lines)
    {
      Text(TEXT_X, y, line, font);
      y += LINE_H;
    }

    const std::string console = ConsoleLine(m_game.platform, m_game.region);
    Text(TEXT_X, CONSOLE_Y, console.substr(0, TEXT_COLUMNS), font);
    Text(TEXT_X, ID_Y, m_game.game_id.empty() ? "No game ID" : m_game.game_id, font);
  }

  m_dirty = false;
  return m_pixels;
}
}  // namespace Dolphin3DS
