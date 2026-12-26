// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/TopView.h"

#include <algorithm>
#include <span>
#include <utility>
#include <vector>

#include "Dolphin3DS/UI/Art.h"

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
  UI::DrawArt(canvas, UI::Art::Logo, 66, HEADER.CenterY());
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
    DrawPicture(canvas, gamecube ? UI::Art::GameCube : UI::Art::Wii, CONSOLE_CARD.CenterX(),
                CONSOLE_CARD.CenterY());
  }
  else
  {
    UI::DrawArt(canvas, UI::Art::Logo, CONSOLE_CARD.CenterX(), CONSOLE_CARD.CenterY());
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
