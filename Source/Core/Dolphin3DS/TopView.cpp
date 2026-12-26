// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/TopView.h"

#include <algorithm>
#include <span>
#include <utility>
#include <vector>

// DOLPHIN3DS_UI_ART is the path of resources/ui-art.bin: pictures one after the other, each with
// its width and height (16 bits each) and its pixels (ARGB).
__asm__(".section .rodata.dolphin3ds_ui_art, \"a\"\n"
        ".balign 4\n"
        ".global dolphin3ds_ui_art\n"
        "dolphin3ds_ui_art:\n"
        ".incbin \"" DOLPHIN3DS_UI_ART "\"\n"
        ".previous\n");
extern "C" const unsigned char dolphin3ds_ui_art[];

namespace Dolphin3DS
{
namespace
{
constexpr UI::Color NIGHT{0, 22, 48};
constexpr UI::Color NAVY{0, 32, 70};
constexpr UI::Color WHITE_TEXT{255, 255, 255};
constexpr UI::Color SOFT_TEXT{160, 180, 205};

constexpr UI::Rect HEADER{0, 0, 400, 41};
constexpr UI::Rect BANNER_CARD{7, 73, 205, 56};
constexpr UI::Rect NAME_CARD{7, 138, 205, 56};
constexpr UI::Rect CONSOLE_CARD{232, 63, 140, 137};
constexpr UI::Rect INFO_PILL{45, 207, 310, 28};

enum class Art
{
  Logo,
  GameCube,
  Wii,
};

UI::Image LoadPicture(Art art)
{
  const unsigned char* data = dolphin3ds_ui_art;
  for (int i = 0;; ++i)
  {
    const int width = data[0] | data[1] << 8;
    const int height = data[2] | data[3] << 8;
    data += 4;
    if (i == static_cast<int>(art))
    {
      UI::Image image{width, height, std::vector<u32>(width * height)};
      for (u32& pixel : image.pixels)
      {
        pixel = data[0] | data[1] << 8 | data[2] << 16 | static_cast<u32>(data[3]) << 24;
        data += 4;
      }
      return image;
    }
    data += 4 * width * height;
  }
}

void DrawPicture(UI::Canvas& canvas, Art art, int center_x, int center_y)
{
  const UI::Image image = LoadPicture(art);
  canvas.DrawImage({center_x - image.width / 2, center_y - image.height / 2, image.width,
                    image.height},
                   0, image);
}

std::string ConsoleName(const std::string& platform)
{
  if (platform == "GC")
    return "GameCube";
  if (platform == "Wii")
    return "Wii";
  if (platform == "WAD")
    return "Wii (WAD)";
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
  m_art = {};
  m_dirty = true;
}

void TopView::SetArt(const std::uint8_t* rgba, int width, int height)
{
  m_art = {};
  m_dirty = true;
  if (width <= 0 || height <= 0)
    return;
  UI::Image image{width, height, std::vector<u32>(std::size_t(width) * height)};
  for (u32& pixel : image.pixels)
  {
    pixel = static_cast<u32>(rgba[3]) << 24 | rgba[0] << 16 | rgba[1] << 8 | rgba[2];
    rgba += 4;
  }
  if (width * ART_HEIGHT > height * ART_WIDTH)
    m_art = UI::Scale(image, ART_WIDTH, std::max(height * ART_WIDTH / width, 1));
  else
    m_art = UI::Scale(image, std::max(width * ART_HEIGHT / height, 1), ART_HEIGHT);
}

void TopView::Draw(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  canvas.FillRect(HEADER, NAVY);
  DrawPicture(canvas, Art::Logo, 66, HEADER.CenterY());
  canvas.DrawTextIn({102, 0, 292, HEADER.height}, "Dolphin-3DS-Refined", Font::Title, WHITE_TEXT,
                    Align::Center);

  canvas.FillRoundedRect(BANNER_CARD, 12, NAVY);
  if (!m_art.IsEmpty())
  {
    canvas.DrawImage({BANNER_CARD.CenterX() - m_art.width / 2,
                      BANNER_CARD.CenterY() - m_art.height / 2, m_art.width, m_art.height},
                     0, m_art);
  }
  else
  {
    canvas.DrawTextIn(BANNER_CARD, m_game.title.empty() ? "No games" : "No banner", Font::Body,
                      SOFT_TEXT, Align::Center);
  }

  canvas.FillRoundedRect(NAME_CARD, 12, NAVY);
  const UI::Rect name = NAME_CARD.Shrink(8, 5);
  if (UI::GetTextWidth(m_game.title, Font::Title) <= name.width)
  {
    canvas.DrawTextIn(name, m_game.title, Font::Title, WHITE_TEXT, Align::Center);
  }
  else
  {
    const int height = std::min(UI::GetParagraphHeight(m_game.title, Font::Strong, name.width),
                                name.height);
    canvas.DrawParagraph({name.x, name.CenterY() - height / 2, name.width, height}, m_game.title,
                         Font::Strong, WHITE_TEXT, Align::Center);
  }

  canvas.FillRoundedRect(CONSOLE_CARD, 24, NAVY);
  const bool gamecube = m_game.platform == "GC";
  if (gamecube || m_game.platform == "Wii" || m_game.platform == "WAD")
  {
    DrawPicture(canvas, gamecube ? Art::GameCube : Art::Wii, CONSOLE_CARD.CenterX(),
                CONSOLE_CARD.CenterY());
  }
  else
  {
    DrawPicture(canvas, Art::Logo, CONSOLE_CARD.CenterX(), CONSOLE_CARD.CenterY());
  }

  if (!m_game.title.empty())
  {
    const std::string info = ConsoleLine(m_game.platform, m_game.region) + " - " +
                             (m_game.game_id.empty() ? "No game ID" : m_game.game_id);
    canvas.FillRoundedRect(INFO_PILL, 8, NAVY);
    canvas.DrawTextIn(INFO_PILL, UI::Shorten(info, Font::Strong, INFO_PILL.width - 12),
                      Font::Strong, WHITE_TEXT, Align::Center);
  }
  m_dirty = false;
}
}  // namespace Dolphin3DS
