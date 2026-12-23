// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/MenuView.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace Dolphin3DS
{
namespace
{
constexpr std::uint32_t BACKGROUND = 0x999999;
constexpr std::uint32_t PANEL = 0xCCCCCC;
constexpr std::uint32_t BLACK = 0x000000;
constexpr std::uint32_t CURSOR = 0x00FFFF;
constexpr std::uint32_t SWITCH_ON = 0x2EA44F;
constexpr std::uint32_t SWITCH_OFF = 0x666666;
constexpr std::uint32_t WHITE = 0xFFFFFF;

// Game list
constexpr int VISIBLE_GAMES = 6;
constexpr int ROW_X = 9;
constexpr int ROW_Y = 13;
constexpr int ROW_W = 302;
constexpr int ROW_H = 23;
constexpr int ROW_PITCH = 32;

// The round button in the bottom-right corner: settings, or back from them.
constexpr int BUTTON_X = 295;
constexpr int BUTTON_Y = 220;
constexpr int BUTTON_R = 16;

// Settings
constexpr int TAB_Y = 6;
constexpr int TAB_H = 24;
constexpr int TAB_W = 98;
constexpr int TAB_PITCH = 102;
constexpr int OPTION_Y = 40;
constexpr int OPTION_H = 32;
constexpr int OPTION_PITCH = 40;
constexpr int VISIBLE_OPTIONS = 4;
constexpr int CLOCK_STEP = 5;

// A finger that moves further than this is scrolling, not tapping.
constexpr int DRAG_DISTANCE = 8;

struct Option
{
  const char* name;
  const char* description;
  int console = -1;  // for a CPU clock: 0 = GameCube, 1 = Wii. Otherwise the option is a switch.
};
struct Tab
{
  const char* name;
  int count;
  Option options[6];
};
// The switches come first, in the order of Settings::Get/Set...Choice.
constexpr Tab TABS[MenuView::NUM_TABS] = {
    {"CPU",
     6,
     {{"JIT", "Fastest"},
      {"JIT (compat.)", "Slower. Try if games crash"},
      {"Cached interpreter", "Much slower"},
      {"Interpreter", "Slowest"},
      {"Virtual GC CPU clock", "", 0},
      {"Virtual Wii CPU clock", "", 1}}},
    {"Video",
     3,
     {{"3DS GPU", "Fastest"},
      {"3DS GPU (compat.)", "If something looks wrong"},
      {"Software", "Very slow, for testing"}}},
    {"Dual core",
     3,
     {{"Always (fastest)", "Game may run ahead of video"},
      {"Always, in step", "If a game hangs or flickers"},
      {"Only if stable", "Uses Dolphin's game list"}}},
};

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

bool InButton(int x, int y)
{
  const int dx = x - BUTTON_X;
  const int dy = y - BUTTON_Y;
  return dx * dx + dy * dy <= (BUTTON_R + 4) * (BUTTON_R + 4);
}
}  // namespace

void MenuView::SetGames(std::vector<Game> games, std::string games_dir)
{
  m_games = std::move(games);
  for (Game& game : m_games)
    game.title = ToAscii(game.title);
  m_games_dir = ToAscii(games_dir);
  m_cursor = 0;
  m_first = 0;
  m_dirty = true;
}

void MenuView::SetClock(int console, int percent)
{
  m_clocks[console] = std::clamp(percent, Settings::MIN_CPU_CLOCK, Settings::MAX_CPU_CLOCK);
  m_dirty = true;
}

void MenuView::SetNotice(std::string notice)
{
  m_notice = std::move(notice);
  m_dirty = true;
}

void MenuView::ShowSettings(bool show)
{
  m_in_settings = show;
  ShowTab(m_tab);
}

void MenuView::ShowTab(int tab)
{
  m_tab = tab;
  m_row = 0;
  m_first_row = 0;
  m_dirty = true;
}

void MenuView::MoveRow(int delta)
{
  const int row = std::clamp(m_row + delta, 0, TABS[m_tab].count - 1);
  if (row != m_row)
    m_dirty = true;
  m_row = row;
  m_first_row = std::clamp(m_first_row, std::max(m_row - VISIBLE_OPTIONS + 1, 0), m_row);
}

// Dragging scrolls the list on the screen, an entry at a time.
void MenuView::Drag(int y)
{
  const int count = m_in_settings ? TABS[m_tab].count : static_cast<int>(m_games.size());
  const int visible = m_in_settings ? VISIBLE_OPTIONS : VISIBLE_GAMES;
  const int pitch = m_in_settings ? OPTION_PITCH : ROW_PITCH;
  int& first = m_in_settings ? m_first_row : m_first;
  int& cursor = m_in_settings ? m_row : m_cursor;
  while (std::abs(y - m_drag_y) >= pitch)
  {
    const int step = y < m_drag_y ? 1 : -1;
    m_drag_y -= step * pitch;
    const int new_first = std::clamp(first + step, 0, std::max(count - visible, 0));
    if (new_first == first)
      continue;
    first = new_first;
    cursor = std::clamp(cursor, first, first + visible - 1);
    m_dirty = true;
  }
}

void MenuView::MoveCursor(int delta)
{
  const int last = static_cast<int>(m_games.size()) - 1;
  const int cursor = std::clamp(m_cursor + delta, 0, std::max(last, 0));
  if (cursor != m_cursor)
    m_dirty = true;
  m_cursor = cursor;
  ScrollToCursor();
}

void MenuView::ScrollToCursor()
{
  m_first = std::clamp(m_first, std::max(m_cursor - VISIBLE_GAMES + 1, 0), m_cursor);
}

MenuView::Action MenuView::Select(int row)
{
  m_row = row;
  m_dirty = true;
  if (m_choices[m_tab] == row)
    return Action::None;
  m_choices[m_tab] = row;
  return Action::ChangeSetting;
}

MenuView::Action MenuView::Tap(int x, int y)
{
  if (InButton(x, y))
  {
    ShowSettings(!m_in_settings);
    return Action::None;
  }

  if (m_in_settings)
  {
    if (y >= TAB_Y && y < TAB_Y + TAB_H)
    {
      ShowTab(std::clamp((x - ROW_X) / TAB_PITCH, 0, NUM_TABS - 1));
    }
    else if (y >= OPTION_Y && (y - OPTION_Y) % OPTION_PITCH < OPTION_H)
    {
      const int slot = (y - OPTION_Y) / OPTION_PITCH;
      const int row = m_first_row + slot;
      if (slot >= VISIBLE_OPTIONS || row >= TABS[m_tab].count || x < ROW_X || x >= ROW_X + ROW_W)
        return Action::None;
      const int console = TABS[m_tab].options[row].console;
      if (console < 0)
        return Select(row);
      m_row = row;
      m_edited_clock = console;
      m_dirty = true;
      return Action::TypeClock;
    }
    return Action::None;
  }

  if (x < ROW_X || x >= ROW_X + ROW_W || y < ROW_Y || (y - ROW_Y) % ROW_PITCH >= ROW_H)
    return Action::None;
  const int row = (y - ROW_Y) / ROW_PITCH;
  const int game = m_first + row;
  if (row >= VISIBLE_GAMES || game >= static_cast<int>(m_games.size()))
    return Action::None;
  // The first tap chooses a game, a tap on the chosen one starts it.
  if (game == m_cursor)
    return Action::Play;
  m_cursor = game;
  m_dirty = true;
  return Action::None;
}

MenuView::Action MenuView::Update(const Input& input)
{
  if (m_wait_for_release)
  {
    m_wait_for_release = input.touching;
  }
  else if (input.touching)
  {
    if (!m_was_touching)
    {
      m_was_touching = true;
      m_dragged = false;
      m_start_x = input.x;
      m_start_y = m_drag_y = input.y;
    }
    m_last_x = input.x;
    m_last_y = input.y;
    if (std::abs(input.x - m_start_x) > DRAG_DISTANCE ||
        std::abs(input.y - m_start_y) > DRAG_DISTANCE)
    {
      m_dragged = true;
    }
    if (m_dragged)
      Drag(input.y);
    return Action::None;
  }
  else if (m_was_touching)
  {
    m_was_touching = false;
    if (m_dragged)
      return Action::None;
    if (!m_notice.empty())
      SetNotice({});
    return Tap(m_last_x, m_last_y);
  }

  if (!m_notice.empty() && (input.up || input.down || input.left || input.right || input.accept ||
                            input.back || input.prev_tab || input.next_tab))
  {
    SetNotice({});
  }

  if (input.open_settings || (m_in_settings && input.back))
  {
    ShowSettings(!m_in_settings);
    return Action::None;
  }

  if (m_in_settings)
  {
    if (input.prev_tab || input.next_tab)
      ShowTab((m_tab + (input.next_tab ? 1 : NUM_TABS - 1)) % NUM_TABS);
    MoveRow((input.down ? 1 : 0) - (input.up ? 1 : 0));

    const int console = TABS[m_tab].options[m_row].console;
    if (console < 0)
      return input.accept ? Select(m_row) : Action::None;
    m_edited_clock = console;
    if (input.accept)
      return Action::TypeClock;
    const int old_clock = m_clocks[console];
    if (input.left || input.right)
      SetClock(console, old_clock + (input.right ? CLOCK_STEP : -CLOCK_STEP));
    return m_clocks[console] != old_clock ? Action::ChangeClock : Action::None;
  }

  if (input.up)
    MoveCursor(-1);
  if (input.down)
    MoveCursor(1);
  if (input.rescan)
    return Action::Rescan;
  if (input.accept && !m_games.empty())
    return Action::Play;
  return Action::None;
}

void MenuView::Fill(int x, int y, int w, int h, std::uint32_t color)
{
  for (int py = std::max(y, 0); py < std::min(y + h, HEIGHT); ++py)
  {
    for (int px = std::max(x, 0); px < std::min(x + w, WIDTH); ++px)
      m_pixels[py * WIDTH + px] = color;
  }
}

// A panel with a black outline and cut corners.
void MenuView::Box(int x, int y, int w, int h, std::uint32_t fill)
{
  Fill(x + 2, y, w - 4, h, BLACK);
  Fill(x, y + 2, w, h - 4, BLACK);
  Fill(x + 1, y + 1, w - 2, h - 2, BLACK);
  Fill(x + 2, y + 1, w - 4, h - 2, fill);
  Fill(x + 1, y + 2, w - 2, h - 4, fill);
}

void MenuView::Text(int x, int y, const std::string& text, int max_chars, std::uint32_t color)
{
  std::string shown = text;
  if (static_cast<int>(shown.size()) > max_chars)
    shown = shown.substr(0, max_chars - 3) + "...";
  for (const char c : shown)
  {
    const std::uint8_t* glyph = m_font + static_cast<unsigned char>(c) * 8;
    for (int row = 0; row < 8; ++row)
    {
      for (int column = 0; column < 8; ++column)
      {
        if (glyph[row] & (0x80 >> column))
          Fill(x + column, y + row, 1, 1, color);
      }
    }
    x += 8;
  }
}

void MenuView::Gear(int cx, int cy)
{
  for (int dy = -BUTTON_R; dy <= BUTTON_R; ++dy)
  {
    for (int dx = -BUTTON_R; dx <= BUTTON_R; ++dx)
    {
      const float r = std::sqrt(float(dx * dx + dy * dy));
      if (r > BUTTON_R)
        continue;
      const float teeth = std::cos(8.0f * std::atan2(float(dy), float(dx)));
      std::uint32_t color = 0xCFE2F3;
      if (r > BUTTON_R - 1)
        color = BLACK;
      else if (r > 4.0f && r <= (teeth > 0 ? 12.0f : 9.0f))
        color = 0x8E8EAF;
      Fill(cx + dx, cy + dy, 1, 1, color);
    }
  }
}

void MenuView::ScrollBar(int top, int track, int first, int visible, int count)
{
  if (count <= visible)
    return;
  const int height = std::max(track * visible / count, 8);
  Fill(317, top + (track - height) * first / (count - visible), 2, height, BLACK);
}

const std::vector<std::uint32_t>& MenuView::Draw(const std::uint8_t* font)
{
  m_font = font;
  Fill(0, 0, WIDTH, HEIGHT, BACKGROUND);

  if (m_in_settings)
  {
    for (int i = 0; i < NUM_TABS; ++i)
    {
      const int x = ROW_X + i * TAB_PITCH;
      const std::string name = TABS[i].name;
      Box(x, TAB_Y, TAB_W, TAB_H, i == m_tab ? WHITE : PANEL);
      Text(x + (TAB_W - 8 * static_cast<int>(name.size())) / 2, TAB_Y + 8, name, 11);
    }
    const auto& tab = TABS[m_tab];
    for (int slot = 0; slot < VISIBLE_OPTIONS && m_first_row + slot < tab.count; ++slot)
    {
      const int i = m_first_row + slot;
      const Option& option = tab.options[i];
      const int y = OPTION_Y + slot * OPTION_PITCH;
      if (i == m_row)
        Fill(ROW_X - 4, y - 3, ROW_W + 8, OPTION_H + 6, CURSOR);
      Box(ROW_X, y, ROW_W, OPTION_H, PANEL);
      Text(ROW_X + 7, y + 6, option.name, 29);
      std::string description = option.description;
      if (option.console >= 0)
      {
        const int percent = m_clocks[option.console];
        description = percent == 100 ? "Normal speed" : "Underclocked";
        const std::string value = std::to_string(percent) + "%";
        Box(248, y + 6, 56, 20, WHITE);
        Text(276 - 4 * static_cast<int>(value.size()), y + 12, value, 4);
      }
      else
      {
        const bool on = m_choices[m_tab] == i;
        Box(260, y + 8, 40, 16, on ? SWITCH_ON : SWITCH_OFF);
        Box(on ? 285 : 261, y + 9, 14, 14, WHITE);
      }
      Text(ROW_X + 7, y + 19, description, 29, 0x444444);
    }
    ScrollBar(OPTION_Y, VISIBLE_OPTIONS * OPTION_PITCH - (OPTION_PITCH - OPTION_H), m_first_row,
              VISIBLE_OPTIONS, tab.count);
    const bool on_clock = tab.options[m_row].console >= 0;
    Text(12, 210, on_clock ? "A: Type value  B: Back" : "A: Switch on   B: Back", 32);
    if (!m_notice.empty())
      Text(12, 224, m_notice, 33);
    else
      Text(12, 224, on_clock ? "Left/Right: 5%  L/R: Tab" : "L/R: Change tab", 32);
    Box(BUTTON_X - BUTTON_R, BUTTON_Y - BUTTON_R, 2 * BUTTON_R, 2 * BUTTON_R, PANEL);
    Text(BUTTON_X - 8, BUTTON_Y - 4, "<-", 2);
  }
  else
  {
    const int count = static_cast<int>(m_games.size());
    for (int i = 0; i < VISIBLE_GAMES && m_first + i < count; ++i)
    {
      const int game = m_first + i;
      const int y = ROW_Y + i * ROW_PITCH;
      if (game == m_cursor)
        Fill(ROW_X - 4, y - 4, ROW_W + 8, ROW_H + 8, CURSOR);
      Box(ROW_X, y, ROW_W, ROW_H, PANEL);
      Text(ROW_X + 6, y + 8, m_games[game].title, 31);
      Text(ROW_X + ROW_W - 30, y + 8, m_games[game].platform, 3, 0x444444);
    }
    if (count == 0)
    {
      Text(12, 60, "No games found.", 37);
      Text(12, 80, "Copy your games to:", 37);
      Text(12, 92, m_games_dir, 37);
      Text(12, 112, "Then press X.", 37);
    }
    ScrollBar(ROW_Y, VISIBLE_GAMES * ROW_PITCH - (ROW_PITCH - ROW_H), m_first, VISIBLE_GAMES,
              count);
    Text(12, 210, count ? "A: Play      X: Rescan" : "X: Rescan", 32);
    Text(12, 224, "START: Exit  SELECT: Settings", 32);
    Gear(BUTTON_X, BUTTON_Y);
  }

  m_dirty = false;
  return m_pixels;
}
}  // namespace Dolphin3DS
