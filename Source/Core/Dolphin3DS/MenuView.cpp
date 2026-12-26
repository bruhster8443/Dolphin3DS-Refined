// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/MenuView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

// Settings: the list of categories, and the list of options in one of them.
constexpr int CATEGORY_X = 18;
constexpr int CATEGORY_Y = 9;
constexpr int CATEGORY_W = 284;
constexpr int CATEGORY_H = 36;
constexpr int CATEGORY_PITCH = 46;
constexpr int OPTION_Y = 32;
constexpr int OPTION_H = 32;
constexpr int OPTION_PITCH = 40;
constexpr int VISIBLE_OPTIONS = 4;
constexpr int CLOCK_STEP = 5;

// While a game runs, after the concept drawings.
constexpr UI::Color NIGHT{0, 22, 48};
constexpr UI::Color NAVY{0, 32, 70};
constexpr UI::Color NAVY_BRIGHT{0, 48, 101};
constexpr UI::Color CYAN{0, 255, 255};
constexpr UI::Color PLAY{74, 134, 232};
constexpr UI::Color WHITE_TEXT{255, 255, 255};
constexpr UI::Color SOFT_TEXT{160, 180, 205};
constexpr UI::Rect HEADER{0, 0, 320, 20};
constexpr UI::Rect FOOTER{0, 219, 320, 21};
constexpr UI::Rect STATUS_CARD{6, 150, 308, 61};
constexpr UI::Rect MENU_CARD{6, 32, 308, 115};
constexpr UI::Rect MENU_PILL{81, 86, 158, 45};
constexpr UI::Rect BOOST_SWITCH{238, 173, 62, 26};
constexpr UI::Rect BOOST_AREA{228, 150, 86, 61};  // what a tap on the switch may hit
constexpr UI::Rect RESUME{5, 25, 310, 45};
constexpr UI::Rect HOME_BUTTONS[] = {
    {3, 78, 154, 45}, {163, 78, 154, 45}, {3, 133, 154, 45}, {163, 133, 154, 45}};

// A finger that moves further than this is scrolling, not tapping.
constexpr int DRAG_DISTANCE = 8;

// A switch that turns its setting on and off, rather than choosing one value of several.
constexpr int TOGGLE = -1;

// The list of choices that a selector opens, in the middle of the screen.
constexpr int POPUP_X = 60;
constexpr int POPUP_W = 200;
constexpr int POPUP_TITLE_H = 24;
constexpr int CHOICE_H = 26;
constexpr int CHOICE_PITCH = 30;

int PopupHeight(int count)
{
  return POPUP_TITLE_H + count * CHOICE_PITCH + 2;
}

constexpr const char* FRAMESKIP_CHOICES[] = {"Off", "1 frame", "2 frames", "3 frames", "Auto"};
constexpr const char* SCREEN_CHOICES[] = {"4:3", "Stretched"};

enum class Kind
{
  Switch,
  Clock,     // a CPU clock, typed in
  Selector,  // one of a list of choices
  Button,    // does something at once
};

struct Option
{
  const char* name;
  const char* description;
  int setting = 0;
  int value = 0;
  int console = -1;  // for a CPU clock: 0 = GameCube, 1 = Wii
  Kind kind = Kind::Switch;
  const char* const* choices = nullptr;  // for a selector
  int num_choices = 0;
  bool live = false;  // can be changed while a game runs
  bool game_only = false;
};
struct Category
{
  const char* name;
  int count;
  Option options[9];
};
using M = MenuView;
// The values are those of Settings::Get/Set...Choice.
constexpr Category PAGES[M::NUM_PAGES] = {
    {"CPU",
     9,
     {{"JIT", "Fastest", M::CPU_CORE, 0},
      {"JIT (compat.)", "Slower. Try if games crash", M::CPU_CORE, 1},
      {"Cached interpreter", "Much slower", M::CPU_CORE, 2},
      {"Interpreter", "Slowest", M::CPU_CORE, 3},
      {"Virtual GC CPU clock", "", 0, 0, 0, Kind::Clock, nullptr, 0, true},
      {"Virtual Wii CPU clock", "", 0, 0, 1, Kind::Clock, nullptr, 0, true},
      {"Dual core: fastest", "Game may run ahead of video", M::DUAL_CORE, 0},
      {"Dual core: in step", "If a game hangs or flickers", M::DUAL_CORE, 1},
      {"Dual core: if stable", "Uses Dolphin's game list", M::DUAL_CORE, 2}}},
    {"Video and Audio",
     5,
     {{"3DS GPU", "Fastest", M::RENDERER, 0},
      {"3DS GPU (compat.)", "If something looks wrong", M::RENDERER, 1},
      {"Software video", "Very slow, for testing", M::RENDERER, 2},
      {"Audio", "Game sound", M::AUDIO, TOGGLE, -1, Kind::Switch, nullptr, 0, true},
      {"Screen size", "Shape of the picture", M::SCREEN_SIZE, 0, -1, Kind::Selector,
       SCREEN_CHOICES, 2, true}}},
    {"Emulator",
     4,
     {{"Frameskip", "Frames left undrawn", M::FRAMESKIP, 0, -1, Kind::Selector,
       FRAMESKIP_CHOICES, 5, true},
      {"Bottom screen", "Off: tap or SELECT for menu", M::BOTTOM_SCREEN, TOGGLE, -1, Kind::Switch,
       nullptr, 0, true, true},
      {"VI Skip", "Risky: games may freeze", M::VI_SKIP, TOGGLE},
      {"Reset to defaults", "Restores every setting", 0, 0, -1, Kind::Button}}},
    {"Controls", 0, {}},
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

void MenuView::EnterGame(GameInfo game)
{
  m_game_info = std::move(game);
  m_game_info.title = ToAscii(m_game_info.title);
  m_game_info.game_id = ToAscii(m_game_info.game_id);
  m_stats = {};
  m_notice.clear();
  m_in_game = true;
  ShowSettings(false);
  Resume();
}

void MenuView::LeaveGame()
{
  m_in_game = false;
  ShowSettings(false);
}

void MenuView::SetStats(const Stats& stats)
{
  m_stats = stats;
  if (!m_in_settings)
    m_dirty = true;
}

std::vector<int> MenuView::Rows(int page) const
{
  std::vector<int> rows;
  for (int i = 0; i < PAGES[page].count; ++i)
  {
    const Option& option = PAGES[page].options[i];
    const bool other_console = option.console >= 0 && option.console != (m_game_info.wii ? 1 : 0);
    if (m_in_game ? option.live && !other_console : !option.game_only)
      rows.push_back(i);
  }
  return rows;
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
  m_category = m_in_game ? -1 : 0;
  ShowPage(PAGE_HOME);
}

void MenuView::ShowPage(int page)
{
  m_page = page;
  m_popup = -1;
  m_row = 0;
  m_first_row = 0;
  m_dirty = true;
}

// From a category to the list of them, and from there to the games, or back to the game.
MenuView::Action MenuView::Back()
{
  if (m_page != PAGE_HOME)
  {
    ShowPage(PAGE_HOME);
    return Action::None;
  }
  ShowSettings(false);
  return m_in_game ? Action::CloseSettings : Action::None;
}

void MenuView::MoveRow(int delta)
{
  if (m_page == PAGE_HOME)
  {
    const int category = std::clamp(m_category + delta, 0, NUM_PAGES - 1);
    if (category != m_category)
      m_dirty = true;
    m_category = category;
    return;
  }
  const int count = static_cast<int>(Rows(m_page).size());
  const int row = std::clamp(m_row + delta, 0, std::max(count - 1, 0));
  if (row != m_row)
    m_dirty = true;
  m_row = row;
  m_first_row = std::clamp(m_first_row, std::max(m_row - VISIBLE_OPTIONS + 1, 0), m_row);
}

// In a game: "Resume Game", and under it the categories in two columns.
MenuView::Action MenuView::MoveHome(const Input& input)
{
  if (input.back)
    return Back();
  int item = m_category;
  if (input.down)
    item = item < 0 ? PAGE_CPU : item < 2 ? item + 2 : item;
  if (input.up)
    item = item >= 2 ? item - 2 : -1;
  if ((input.left || input.right) && item >= 0)
    item = input.right ? (item | 1) : (item & ~1);
  if (item != m_category)
    m_dirty = true;
  m_category = item;
  return input.accept ? EnterHomeItem() : Action::None;
}

MenuView::Action MenuView::EnterHomeItem()
{
  if (m_category < 0)
    return Back();
  ShowPage(m_category);
  return Action::None;
}

// Dragging scrolls the list on the screen, an entry at a time.
void MenuView::Drag(int y)
{
  if (m_popup >= 0 || (m_in_settings && m_page == PAGE_HOME) || (m_in_game && !m_in_settings))
    return;
  const int count = static_cast<int>(m_in_settings ? Rows(m_page).size() : m_games.size());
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
  const Option& option = PAGES[m_page].options[Rows(m_page)[row]];
  m_row = row;
  m_dirty = true;
  switch (option.kind)
  {
  case Kind::Clock:
    m_edited_clock = option.console;
    // The keyboard can't be brought up over a running game.
    return m_in_game ? Action::None : Action::TypeClock;
  case Kind::Selector:
    m_popup = row;
    m_popup_row = std::clamp(m_choices[option.setting], 0, option.num_choices - 1);
    return Action::None;
  case Kind::Button:
    return Action::ResetDefaults;
  case Kind::Switch:
    break;
  }
  const int value = option.value == TOGGLE ? !m_choices[option.setting] : option.value;
  return SetSelected(option.setting, value);
}

MenuView::Action MenuView::SetSelected(int setting, int value)
{
  if (m_choices[setting] == value)
    return Action::None;
  m_choices[setting] = value;
  m_edited_setting = setting;
  return Action::ChangeSetting;
}

MenuView::Action MenuView::StepClock(int console, int delta)
{
  m_edited_clock = console;
  const int old_clock = m_clocks[console];
  SetClock(console, old_clock + delta);
  return m_clocks[console] != old_clock ? Action::ChangeClock : Action::None;
}

MenuView::Action MenuView::Pick(int choice)
{
  const int setting = PAGES[m_page].options[Rows(m_page)[m_popup]].setting;
  ClosePopup();
  return SetSelected(setting, choice);
}

void MenuView::ClosePopup()
{
  m_popup = -1;
  m_dirty = true;
}

// A tap on a choice takes it, one outside the list closes it.
MenuView::Action MenuView::TapPopup(int x, int y)
{
  const int count = PAGES[m_page].options[Rows(m_page)[m_popup]].num_choices;
  const int top = (HEIGHT - PopupHeight(count)) / 2;
  if (InButton(x, y) || x < POPUP_X || x >= POPUP_X + POPUP_W || y < top ||
      y >= top + PopupHeight(count))
  {
    ClosePopup();
    return Action::None;
  }
  const int first = top + POPUP_TITLE_H;
  if (y < first || (y - first) % CHOICE_PITCH >= CHOICE_H || (y - first) / CHOICE_PITCH >= count)
    return Action::None;
  return Pick((y - first) / CHOICE_PITCH);
}

// Anywhere but on the Boost switch opens the menu.
MenuView::Action MenuView::TapGame(int x, int y)
{
  if (m_choices[BOTTOM_SCREEN] != 0 && BOOST_AREA.Contains(x, y))
    return Action::ToggleBoost;
  ShowSettings(true);
  return Action::OpenSettings;
}

MenuView::Action MenuView::Tap(int x, int y)
{
  if (m_popup >= 0)
    return TapPopup(x, y);
  if (m_in_game && !m_in_settings)
    return TapGame(x, y);

  if (m_in_game && m_page == PAGE_HOME)
  {
    int item = RESUME.Contains(x, y) ? -1 : NUM_PAGES;
    for (int i = 0; i < NUM_PAGES; ++i)
    {
      if (HOME_BUTTONS[i].Contains(x, y))
        item = i;
    }
    if (item == NUM_PAGES)
      return Action::None;
    m_category = item;
    m_dirty = true;
    return EnterHomeItem();
  }

  if (InButton(x, y))
  {
    if (m_in_settings)
      return Back();
    ShowSettings(true);
    return Action::None;
  }

  if (m_in_settings && m_page == PAGE_HOME)
  {
    if (x >= CATEGORY_X && x < CATEGORY_X + CATEGORY_W && y >= CATEGORY_Y &&
        (y - CATEGORY_Y) % CATEGORY_PITCH < CATEGORY_H &&
        (y - CATEGORY_Y) / CATEGORY_PITCH < NUM_PAGES)
    {
      m_category = (y - CATEGORY_Y) / CATEGORY_PITCH;
      ShowPage(m_category);
    }
    return Action::None;
  }

  if (m_in_settings)
  {
    if (x < ROW_X || x >= ROW_X + ROW_W || y < OPTION_Y || (y - OPTION_Y) % OPTION_PITCH >= OPTION_H)
      return Action::None;
    const int slot = (y - OPTION_Y) / OPTION_PITCH;
    const int row = m_first_row + slot;
    const std::vector<int> rows = Rows(m_page);
    if (slot >= VISIBLE_OPTIONS || row >= static_cast<int>(rows.size()))
      return Action::None;
    const Option& option = PAGES[m_page].options[rows[row]];
    // In a game, the two halves of a clock's value lower and raise it.
    if (m_in_game && option.kind == Kind::Clock && x >= 216)
    {
      m_row = row;
      m_dirty = true;
      return StepClock(option.console, x < 260 ? -CLOCK_STEP : CLOCK_STEP);
    }
    return Select(row);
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
                            input.back))
  {
    SetNotice({});
  }

  if (m_in_game && !m_in_settings)
  {
    if (!input.open_settings)
      return Action::None;
    ShowSettings(true);
    return Action::OpenSettings;
  }

  if (input.open_settings)
  {
    const bool show = !m_in_settings;
    ShowSettings(show);
    return m_in_game && !show ? Action::CloseSettings : Action::None;
  }

  if (m_popup >= 0)
  {
    if (input.back)
    {
      ClosePopup();
      return Action::None;
    }
    const int count = PAGES[m_page].options[Rows(m_page)[m_popup]].num_choices;
    const int row =
        std::clamp(m_popup_row + (input.down ? 1 : 0) - (input.up ? 1 : 0), 0, count - 1);
    if (row != m_popup_row)
      m_dirty = true;
    m_popup_row = row;
    return input.accept ? Pick(m_popup_row) : Action::None;
  }

  if (m_in_settings)
  {
    if (m_in_game && m_page == PAGE_HOME)
      return MoveHome(input);
    if (input.back)
      return Back();
    MoveRow((input.down ? 1 : 0) - (input.up ? 1 : 0));
    if (m_page == PAGE_HOME)
    {
      if (input.accept)
        ShowPage(m_category);
      return Action::None;
    }
    const std::vector<int> rows = Rows(m_page);
    if (rows.empty())
      return Action::None;

    const int console = PAGES[m_page].options[rows[m_row]].console;
    if (console >= 0)
      m_edited_clock = console;
    if (input.accept)
      return Select(m_row);
    if (console < 0 || !(input.left || input.right))
      return Action::None;
    return StepClock(console, input.right ? CLOCK_STEP : -CLOCK_STEP);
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

void MenuView::DrawInGame()
{
  m_canvas.resize(WIDTH * HEIGHT);
  UI::Canvas canvas(m_canvas.data(), WIDTH, HEIGHT);
  if (m_in_settings)
    DrawGameSettings(canvas);
  else
    DrawStatus(canvas);

  // The canvas has RGB565 in columns from the bottom up, the menu RGB in rows from the top.
  for (int x = 0; x < WIDTH; ++x)
  {
    for (int y = 0; y < HEIGHT; ++y)
    {
      const std::uint32_t pixel = m_canvas[x * HEIGHT + (HEIGHT - 1 - y)];
      const std::uint32_t red = pixel >> 11, green = (pixel >> 5) & 0x3f, blue = pixel & 0x1f;
      m_pixels[y * WIDTH + x] = ((red << 3 | red >> 2) << 16) |
                                ((green << 2 | green >> 4) << 8) | (blue << 3 | blue >> 2);
    }
  }
}

void MenuView::DrawStatus(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  if (m_choices[BOTTOM_SCREEN] == 0)
  {
    canvas.FillRect({0, 0, WIDTH, HEIGHT}, {0, 0, 0});
    // Errors, and that the game is being saved, still have to be seen.
    if (!m_stats.message.empty())
      canvas.DrawParagraph({16, 90, 288, 90}, ToAscii(m_stats.message), Font::Body, SOFT_TEXT,
                           Align::Center);
    return;
  }

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  canvas.FillRect(HEADER, NAVY);
  canvas.DrawTextIn(HEADER.Shrink(10, 0), UI::Shorten(m_game_info.title, Font::Strong, 300),
                    Font::Strong, WHITE_TEXT);

  canvas.FillRoundedRect(MENU_CARD, 20, NAVY);
  if (m_stats.message.empty())
  {
    canvas.DrawTextIn({6, 44, 308, 28}, "Touch here or press SELECT", Font::Title, WHITE_TEXT,
                      Align::Center);
  }
  else
  {
    canvas.DrawParagraph({18, 38, 284, 46}, ToAscii(m_stats.message), Font::Body, WHITE_TEXT,
                         Align::Center);
  }
  // The button, lighter at the top.
  for (int y = 0; y < MENU_PILL.height; ++y)
  {
    canvas.SetClip({MENU_PILL.x, MENU_PILL.y + y, MENU_PILL.width, 1});
    const int share = MENU_PILL.height - 1 - y;
    canvas.FillRoundedRect(MENU_PILL, MENU_PILL.height / 2,
                           {static_cast<u8>(144 * share / MENU_PILL.height), 255,
                            static_cast<u8>(110 * share / MENU_PILL.height)});
  }
  canvas.ResetClip();
  canvas.DrawTextIn(MENU_PILL, "Menu", Font::Title, WHITE_TEXT, Align::Center);

  const auto number = [](const char* format, double value) {
    char buffer[32] = "--";
    if (value >= 0)
      std::snprintf(buffer, sizeof(buffer), format, value);
    return std::string(buffer);
  };
  const double rate = m_stats.refresh_rate > 0 ? m_stats.refresh_rate : -1;
  const double vi = rate > 0 && m_stats.speed >= 0 ? rate * m_stats.speed / 100.0 : -1;
  canvas.FillRoundedRect(STATUS_CARD, 18, NAVY);
  canvas.DrawTextIn({10, 157, 82, 18}, "Speed", Font::Title, WHITE_TEXT, Align::Center);
  canvas.DrawTextIn({10, 182, 82, 18}, number("%.0f", m_stats.speed) + "%", Font::Title,
                    WHITE_TEXT, Align::Center);
  canvas.DrawTextIn({92, 156, 136, 18}, number("%.1f", vi) + " of " + number("%.2f", rate) + " VI/s",
                    Font::Strong, WHITE_TEXT, Align::Center);
  canvas.DrawTextIn({92, 186, 136, 18},
                    number("%.0f", m_stats.fps) + " of " + number("%.0f", rate) + " FPS",
                    Font::Strong, WHITE_TEXT, Align::Center);

  // "On 23%" and the like, or "Watching" while it finds out what to leave out.
  const std::string boost = m_stats.boost.empty() ? "Off" : m_stats.boost;
  const bool on = boost.starts_with("On") || boost == "Watching";
  canvas.DrawTextIn({228, 153, 84, 18}, "Boost Mode", Font::Strong, WHITE_TEXT, Align::Center);
  canvas.FillRoundedRect(BOOST_SWITCH, BOOST_SWITCH.height / 2, on ? PLAY : NAVY_BRIGHT);
  canvas.FillCircle(on ? BOOST_SWITCH.Right() - 13 : BOOST_SWITCH.x + 13, BOOST_SWITCH.CenterY(),
                    11, NIGHT);

  canvas.FillRect(FOOTER, NAVY);
  canvas.DrawTextIn(FOOTER.Shrink(6, 0), "Hold SELECT: Stop Game", Font::Body, WHITE_TEXT);
  canvas.DrawTextIn(FOOTER.Shrink(6, 0), "Boost: " + (boost == "Off" ? "OFF" : boost), Font::Body,
                    WHITE_TEXT, Align::Right);
}

void MenuView::DrawGameSettings(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  canvas.FillRect(HEADER, NAVY);
  const std::string title = m_page == PAGE_HOME ?
                                m_game_info.title :
                                std::string(PAGES[m_page].name) + " - " + m_game_info.title;
  canvas.DrawTextIn(HEADER.Shrink(10, 0), UI::Shorten(title, Font::Strong, 300), Font::Strong,
                    WHITE_TEXT);

  if (m_page == PAGE_HOME)
  {
    const auto button = [&canvas](const UI::Rect& rect, bool selected) {
      canvas.FillRoundedRect(rect, 8, NAVY);
      if (selected)
        canvas.DrawRoundedFrame(rect, 8, 3, CYAN);
    };
    button(RESUME, m_category < 0);
    canvas.FillCircle(84, RESUME.CenterY(), 13, PLAY);
    // The triangle on it.
    for (int x = 0; x < 14; ++x)
    {
      const float half = 9.0f * (14 - x) / 14;
      canvas.FillColumn(80 + x, RESUME.CenterY() - half,
                        RESUME.CenterY() + static_cast<int>(half + 0.5f), WHITE_TEXT);
    }
    canvas.DrawTextIn({107, RESUME.y, 150, RESUME.height}, "Resume Game", Font::Title, WHITE_TEXT);
    for (int i = 0; i < NUM_PAGES; ++i)
    {
      button(HOME_BUTTONS[i], i == m_category);
      canvas.DrawTextIn(HOME_BUTTONS[i].Shrink(8, 0),
                        i == PAGE_VIDEO_AUDIO ? "Video / Audio" : PAGES[i].name, Font::Title,
                        WHITE_TEXT);
    }
    canvas.FillRect(FOOTER, NAVY);
    canvas.DrawTextIn(FOOTER.Shrink(4, 0), "A: Enter   B: Resume", Font::Body, WHITE_TEXT);
    return;
  }

  // A category: the same layout as in the menu without a game.
  const Category& page = PAGES[m_page];
  const std::vector<int> rows = Rows(m_page);
  const int count = static_cast<int>(rows.size());
  bool on_clock = false;
  if (count == 0)
  {
    canvas.DrawTextIn({0, 90, WIDTH, 40}, "Nothing to change while playing", Font::Body, SOFT_TEXT,
                      Align::Center);
  }
  for (int slot = 0; slot < VISIBLE_OPTIONS && m_first_row + slot < count; ++slot)
  {
    const int i = m_first_row + slot;
    const Option& option = page.options[rows[i]];
    const UI::Rect row{ROW_X, OPTION_Y + slot * OPTION_PITCH, ROW_W, OPTION_H};
    canvas.FillRoundedRect(row, 7, NAVY);
    if (i == m_row)
    {
      canvas.DrawRoundedFrame(row, 7, 2, CYAN);
      on_clock = option.kind == Kind::Clock;
    }
    std::string description = option.description;
    const UI::Rect box{216, row.y + 6, 88, 20};
    if (option.kind == Kind::Selector)
    {
      canvas.FillRoundedRect(box, 10, NAVY_BRIGHT);
      canvas.DrawTextIn(
          box, option.choices[std::clamp(m_choices[option.setting], 0, option.num_choices - 1)],
          Font::Body, WHITE_TEXT, Align::Center);
    }
    else if (option.kind == Kind::Clock)
    {
      const int percent = m_clocks[option.console];
      description = percent == 100 ? "Normal speed" : "Underclocked";
      canvas.FillRoundedRect(box, 10, NAVY_BRIGHT);
      canvas.DrawTextIn(box.Shrink(8, 0), "<", Font::Strong, WHITE_TEXT);
      canvas.DrawTextIn(box.Shrink(8, 0), ">", Font::Strong, WHITE_TEXT, Align::Right);
      canvas.DrawTextIn(box, std::to_string(percent) + "%", Font::Body, WHITE_TEXT, Align::Center);
    }
    else
    {
      const bool on = m_choices[option.setting] != 0;
      const UI::Rect track{264, row.y + 7, 40, 18};
      canvas.FillRoundedRect(track, 9, on ? PLAY : NAVY_BRIGHT);
      canvas.FillCircle(on ? track.Right() - 9 : track.x + 9, track.CenterY(), 7, WHITE_TEXT);
    }
    canvas.DrawTextIn({row.x + 8, row.y + 2, 200, 15}, option.name, Font::Strong, WHITE_TEXT);
    canvas.DrawTextIn({row.x + 8, row.y + 17, 200, 13},
                      UI::Shorten(description, Font::Small, 196), Font::Small, SOFT_TEXT);
  }

  canvas.FillRect({0, 200, WIDTH, 40}, NAVY);
  const char* controls = m_popup >= 0 ? "A: Select    B: Close" :
                         on_clock || count == 0 ? "B: Back" : "A: Select    B: Back";
  canvas.DrawTextIn({8, 203, 260, 17}, controls, Font::Body, WHITE_TEXT);
  canvas.DrawTextIn({8, 220, 260, 17}, on_clock ? "Left/Right: 5%" : "SELECT: Resume", Font::Body,
                    SOFT_TEXT);
  canvas.FillCircle(BUTTON_X, BUTTON_Y, BUTTON_R, NAVY_BRIGHT);
  canvas.DrawIcon(BUTTON_X, BUTTON_Y, UI::Icon::Back, UI::IconSize::Small, WHITE_TEXT);
  if (m_popup >= 0)
    DrawGamePopup(canvas);
}

void MenuView::DrawGamePopup(UI::Canvas& canvas)
{
  const Option& option = PAGES[m_page].options[Rows(m_page)[m_popup]];
  const int height = PopupHeight(option.num_choices);
  const int top = (HEIGHT - height) / 2;
  const UI::Rect popup{POPUP_X, top, POPUP_W, height};
  canvas.FillRoundedRect(popup, 10, NAVY_BRIGHT);
  canvas.DrawTextIn({POPUP_X, top + 3, POPUP_W, 18}, option.name, UI::Font::Strong, WHITE_TEXT,
                    UI::Align::Center);
  for (int i = 0; i < option.num_choices; ++i)
  {
    const UI::Rect choice{POPUP_X + 8, top + POPUP_TITLE_H + i * CHOICE_PITCH, POPUP_W - 16,
                          CHOICE_H};
    canvas.FillRoundedRect(choice, 7, NAVY);
    if (i == m_popup_row)
      canvas.DrawRoundedFrame(choice, 7, 2, CYAN);
    canvas.DrawTextIn(choice.Shrink(10, 0), option.choices[i], UI::Font::Body, WHITE_TEXT);
    if (i == m_choices[option.setting])
      canvas.FillCircle(choice.Right() - 14, choice.CenterY(), 5, PLAY);
  }
}

void MenuView::DrawPopup()
{
  const Option& option = PAGES[m_page].options[Rows(m_page)[m_popup]];
  const int height = PopupHeight(option.num_choices);
  const int top = (HEIGHT - height) / 2;
  Box(POPUP_X, top, POPUP_W, height, WHITE);
  const std::string title = option.name;
  Text(WIDTH / 2 - 4 * static_cast<int>(title.size()), top + 8, title, 24);
  for (int i = 0; i < option.num_choices; ++i)
  {
    const int y = top + POPUP_TITLE_H + i * CHOICE_PITCH;
    if (i == m_popup_row)
      Fill(POPUP_X + 4, y - 2, POPUP_W - 8, CHOICE_H + 4, CURSOR);
    Box(POPUP_X + 8, y, POPUP_W - 16, CHOICE_H, PANEL);
    Text(POPUP_X + 18, y + 9, option.choices[i], 18);
    if (i == m_choices[option.setting])
      Box(POPUP_X + POPUP_W - 30, y + 7, 12, 12, SWITCH_ON);
  }
}

const std::vector<std::uint32_t>& MenuView::Draw(const std::uint8_t* font)
{
  m_font = font;
  Fill(0, 0, WIDTH, HEIGHT, BACKGROUND);

  if (m_in_game)
  {
    DrawInGame();
  }
  else if (m_in_settings)
  {
    bool on_clock = false;
    if (m_page == PAGE_HOME)
    {
      for (int i = 0; i < NUM_PAGES; ++i)
      {
        const int y = CATEGORY_Y + i * CATEGORY_PITCH;
        const std::string name = PAGES[i].name;
        if (i == m_category)
          Fill(CATEGORY_X - 4, y - 4, CATEGORY_W + 8, CATEGORY_H + 8, CURSOR);
        Box(CATEGORY_X, y, CATEGORY_W, CATEGORY_H, PANEL);
        Text(WIDTH / 2 - 4 * static_cast<int>(name.size()), y + 14, name, 35);
      }
    }
    else
    {
      const Category& page = PAGES[m_page];
      const std::string title = page.name;
      Text(WIDTH / 2 - 4 * static_cast<int>(title.size()), 12, title, 35);
      const std::vector<int> rows = Rows(m_page);
      const int count = static_cast<int>(rows.size());
      for (int slot = 0; slot < VISIBLE_OPTIONS && m_first_row + slot < count; ++slot)
      {
        const int i = m_first_row + slot;
        const Option& option = page.options[rows[i]];
        const int y = OPTION_Y + slot * OPTION_PITCH;
        if (i == m_row)
          Fill(ROW_X - 4, y - 3, ROW_W + 8, OPTION_H + 6, CURSOR);
        Box(ROW_X, y, ROW_W, OPTION_H, PANEL);
        Text(ROW_X + 7, y + 6, option.name, 29);
        std::string description = option.description;
        if (option.kind == Kind::Selector)
        {
          const std::string value =
              option.choices[std::clamp(m_choices[option.setting], 0, option.num_choices - 1)];
          Box(216, y + 6, 88, 20, WHITE);
          Text(260 - 4 * static_cast<int>(value.size()), y + 12, value, 11);
        }
        else if (option.kind == Kind::Button)
        {
          Box(248, y + 6, 56, 20, WHITE);
          Text(256, y + 12, "Reset", 5);
        }
        else if (option.kind == Kind::Clock)
        {
          const int percent = m_clocks[option.console];
          description = percent == 100 ? "Normal speed" : "Underclocked";
          const std::string value = std::to_string(percent) + "%";
          Box(248, y + 6, 56, 20, WHITE);
          Text(276 - 4 * static_cast<int>(value.size()), y + 12, value, 4);
        }
        else
        {
          const int choice = m_choices[option.setting];
          const bool on = option.value == TOGGLE ? choice != 0 : choice == option.value;
          Box(260, y + 8, 40, 16, on ? SWITCH_ON : SWITCH_OFF);
          Box(on ? 285 : 261, y + 9, 14, 14, WHITE);
        }
        Text(ROW_X + 7, y + 19, description, option.kind == Kind::Selector ? 25 : 29,
             0x444444);
      }
      ScrollBar(OPTION_Y, VISIBLE_OPTIONS * OPTION_PITCH - (OPTION_PITCH - OPTION_H), m_first_row,
                VISIBLE_OPTIONS, count);
      on_clock = count > 0 && page.options[rows[m_row]].kind == Kind::Clock;
    }

    const char* controls = "A: Select    B: Back";
    if (m_page == PAGE_HOME)
      controls = "A: Open      B: Back";
    else if (m_page == PAGE_CONTROLS)
      controls = "B: Back";
    else if (on_clock)
      controls = "A: Type value  B: Back";
    if (m_popup >= 0)
      controls = "A: Select    B: Close";
    Text(12, 210, controls, 32);
    if (!m_notice.empty())
      Text(12, 224, m_notice, 33);
    else
      Text(12, 224, on_clock ? "Left/Right: 5%" : "SELECT: Games", 32);
    Box(BUTTON_X - BUTTON_R, BUTTON_Y - BUTTON_R, 2 * BUTTON_R, 2 * BUTTON_R, PANEL);
    Text(BUTTON_X - 8, BUTTON_Y - 4, "<-", 2);
    if (m_popup >= 0)
      DrawPopup();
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
