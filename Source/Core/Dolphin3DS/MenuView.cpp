// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/MenuView.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "Dolphin3DS/UI/Art.h"

namespace Dolphin3DS
{
namespace
{
// Game list
constexpr int VISIBLE_GAMES = 4;
constexpr int ROW_X = 9;
constexpr int ROW_Y = 9;
constexpr int ROW_W = 302;
constexpr int ROW_H = 37;
constexpr int ROW_PITCH = 47;
// A tap below this on the list's footer opens the settings.
constexpr int SETTINGS_HINT_Y = 207;

// The round button in the bottom-right corner: settings, or back from them.
constexpr int BUTTON_X = 295;
constexpr int BUTTON_Y = 220;
constexpr int BUTTON_R = 16;

// Settings
constexpr int OPTION_Y = 32;
constexpr int OPTION_H = 32;
constexpr int OPTION_PITCH = 40;
constexpr int VISIBLE_OPTIONS = 4;
constexpr int CLOCK_STEP = 5;

// The colours and places of the concept drawings.
constexpr UI::Color NIGHT{0, 22, 48};
constexpr UI::Color NAVY{0, 32, 70};
constexpr UI::Color NAVY_BRIGHT{0, 48, 101};
constexpr UI::Color CYAN{0, 255, 255};
constexpr UI::Color PLAY{74, 134, 232};
constexpr UI::Color WHITE_TEXT{255, 255, 255};
constexpr UI::Color SOFT_TEXT{160, 180, 205};
constexpr UI::Color EDITED{255, 220, 40};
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

// The controllers, in the list's order.
enum Controller
{
  GAMECUBE_CONTROLLER,
  REMOTE_UPRIGHT,
  REMOTE_SIDEWAYS,
  REMOTE_NUNCHUK,  // can only be used so far, not changed
  NUM_CONTROLLERS,
};
constexpr const char* CONTROLLER_NAMES[NUM_CONTROLLERS] = {
    "GameCube Controller", "Wiimote (Upright)", "Wiimote (Sideways)", "Wiimote + Nunchuk"};

// The places on the picture of a controller, and the list of controllers above it.
enum class SpotKind
{
  Button,  // one of the buttons that can be moved
  DPad,
  Stick,
  CStick,
  Start,
  Remote,    // anything on the Wii Remote
  Use,       // the button that gives the controller to the running game
  Dropdown,  // always the last one
};
struct Spot
{
  SpotKind kind;
  int button;  // in Settings::GCControls, or a Settings::RemoteInput
  int x;
  int y;
  int radius;
  const char* label;
  const char* name;
  // For what isn't on the picture, but in a box of its own around (x, y).
  int width = 0;
  int height = 0;

  constexpr UI::Rect Box() const { return {x - width / 2, y - height / 2, width, height}; }
};
constexpr Spot GAMECUBE_SPOTS[] = {
    {SpotKind::Button, 0, 164, 103, 12, "A", "A Button"},
    {SpotKind::Button, 1, 145, 112, 9, "B", "B Button"},
    {SpotKind::Button, 2, 183, 99, 10, "X", "X Button"},
    {SpotKind::Button, 3, 158, 86, 10, "Y", "Y Button"},
    {SpotKind::Button, 4, 53, 75, 9, "L", "L Trigger"},
    {SpotKind::Button, 5, 173, 74, 9, "R", "R Trigger"},
    {SpotKind::Button, 6, 106, 195, 0, "Z", "Z Button", 44, 16},
    {SpotKind::DPad, 0, 84, 140, 14, "+", "D-Pad"},
    {SpotKind::Stick, 0, 60, 103, 17, "LS", "Control Stick"},
    {SpotKind::CStick, 0, 139, 141, 15, "C", "C-Stick"},
    {SpotKind::Start, 0, 113, 105, 7, "S", "Start"},
};
// The centers of the picture of the Wii Remote.
constexpr int UPRIGHT_X = 128;
constexpr int UPRIGHT_Y = 130;
constexpr int SIDEWAYS_X = 106;
constexpr int SIDEWAYS_Y = 96;
constexpr Spot UPRIGHT_SPOTS[] = {
    {SpotKind::Remote, Settings::REMOTE_A, 100, 101, 6, "A", "A Button"},
    {SpotKind::Remote, Settings::REMOTE_B, 187, 72, 0, "B", "B Button", 24, 32},
    {SpotKind::Remote, Settings::REMOTE_ONE, 97, 149, 6, "1", "1 Button"},
    {SpotKind::Remote, Settings::REMOTE_TWO, 96, 161, 6, "2", "2 Button"},
    {SpotKind::Remote, Settings::REMOTE_MINUS, 93, 122, 5, "-", "Minus"},
    {SpotKind::Remote, Settings::REMOTE_PLUS, 105, 114, 5, "+", "Plus"},
    {SpotKind::Remote, Settings::REMOTE_HOME, 99, 118, 5, "H", "Home"},
    {SpotKind::Remote, Settings::REMOTE_DPAD, 101, 87, 9, "+", "D-Pad"},
    {SpotKind::Remote, Settings::REMOTE_SHAKE_UPRIGHT, 45, 76, 0, "", "Shake\nUpright", 66, 34},
    {SpotKind::Remote, Settings::REMOTE_SHAKE_SIDEWAYS, 45, 122, 0, "", "Shake\nSideways", 66, 34},
    {SpotKind::Remote, Settings::REMOTE_SWING, 45, 168, 0, "", "Swing", 66, 34},
};
constexpr Spot SIDEWAYS_SPOTS[] = {
    {SpotKind::Remote, Settings::REMOTE_A, 77, 124, 6, "A", "A Button"},
    {SpotKind::Remote, Settings::REMOTE_B, 178, 160, 0, "B", "B Button", 36, 20},
    {SpotKind::Remote, Settings::REMOTE_ONE, 125, 127, 6, "1", "1 Button"},
    {SpotKind::Remote, Settings::REMOTE_TWO, 137, 128, 6, "2", "2 Button"},
    {SpotKind::Remote, Settings::REMOTE_MINUS, 98, 131, 5, "-", "Minus"},
    {SpotKind::Remote, Settings::REMOTE_PLUS, 90, 119, 5, "+", "Plus"},
    {SpotKind::Remote, Settings::REMOTE_HOME, 94, 125, 5, "H", "Home"},
    {SpotKind::Remote, Settings::REMOTE_DPAD, 63, 123, 9, "+", "D-Pad"},
    {SpotKind::Remote, Settings::REMOTE_SHAKE_UPRIGHT, 42, 192, 0, "", "Shake\nUpright", 62, 34},
    {SpotKind::Remote, Settings::REMOTE_SHAKE_SIDEWAYS, 106, 192, 0, "", "Shake\nSideways", 62, 34},
    {SpotKind::Remote, Settings::REMOTE_SWING, 170, 192, 0, "", "Swing", 62, 34},
};
constexpr Spot USE_SPOT{SpotKind::Use, 0, 261, 189, 0, "", "", 94, 40};
constexpr Spot DROPDOWN_SPOT{SpotKind::Dropdown, 0, 83, 33, 0, "", ""};
constexpr UI::Rect DROPDOWN{8, 24, 178, 19};
constexpr int DROPDOWN_LIST_Y = 45;
constexpr int DROPDOWN_ROW_H = 24;
constexpr UI::Rect DROPDOWN_LIST{8, DROPDOWN_LIST_Y, 178, NUM_CONTROLLERS * DROPDOWN_ROW_H + 4};
constexpr UI::Rect CONTROLLER_CARD{8, 46, 196, 167};
constexpr UI::Rect VALUE_CARD{210, 46, 102, 167};

std::vector<Spot> GetSpots(int controller, bool can_use)
{
  std::vector<Spot> spots;
  if (controller == GAMECUBE_CONTROLLER)
    spots.assign(std::begin(GAMECUBE_SPOTS), std::end(GAMECUBE_SPOTS));
  else if (controller == REMOTE_UPRIGHT)
    spots.assign(std::begin(UPRIGHT_SPOTS), std::end(UPRIGHT_SPOTS));
  else if (controller == REMOTE_SIDEWAYS)
    spots.assign(std::begin(SIDEWAYS_SPOTS), std::end(SIDEWAYS_SPOTS));
  if (can_use)
    spots.push_back(USE_SPOT);
  spots.push_back(DROPDOWN_SPOT);
  return spots;
}

// The remote's value is higher up, to leave room for the button under it.
constexpr UI::Rect GetValueBox(int controller)
{
  return {229, controller == GAMECUBE_CONTROLLER ? 176 : 139, 64, 22};
}

bool IsChangeable(SpotKind kind)
{
  return kind == SpotKind::Button || kind == SpotKind::DPad || kind == SpotKind::Stick ||
         kind == SpotKind::Remote;
}

// What X clears.
bool IsClearable(const Spot& spot)
{
  return spot.kind == SpotKind::Button ||
         (spot.kind == SpotKind::Remote && spot.button != Settings::REMOTE_DPAD);
}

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
     5,
     {{"Frameskip", "Frames left undrawn", M::FRAMESKIP, 0, -1, Kind::Selector,
       FRAMESKIP_CHOICES, 5, true},
      {"Bottom screen", "Off: tap or SELECT for menu", M::BOTTOM_SCREEN, TOGGLE, -1, Kind::Switch,
       nullptr, 0, true, true},
      {"VI Skip", "Risky: games may freeze", M::VI_SKIP, TOGGLE},
      {"Fast square root", "Small speed-up in some games", M::FAST_SQRT, TOGGLE},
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
  m_category = -1;
  ShowPage(PAGE_HOME);
}

void MenuView::ShowPage(int page)
{
  if (m_editing)
    FinishEdit(false);
  m_dropdown = false;
  m_spot = 0;
  m_page = page;
  if (page == PAGE_CONTROLS && m_in_game)
  {
    using Wii = Settings::WiiController;
    m_controller = !m_game_info.wii                ? GAMECUBE_CONTROLLER :
                   m_wii_controller == Wii::Upright  ? REMOTE_UPRIGHT :
                   m_wii_controller == Wii::Sideways ? REMOTE_SIDEWAYS :
                                                       REMOTE_NUNCHUK;
  }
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
  if (m_in_settings && m_page == PAGE_CONTROLS)
    return TapControls(x, y);
  if (m_popup >= 0)
    return TapPopup(x, y);
  if (m_in_game && !m_in_settings)
    return TapGame(x, y);

  if (m_in_settings && m_page == PAGE_HOME)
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

  if (m_in_settings && InButton(x, y))
    return Back();
  if (!m_in_settings && y >= SETTINGS_HINT_Y)
  {
    ShowSettings(true);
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

  if (m_in_settings && m_page == PAGE_CONTROLS)
    return UpdateControls(input);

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
    if (m_page == PAGE_HOME)
      return MoveHome(input);
    if (input.back)
      return Back();
    MoveRow((input.down ? 1 : 0) - (input.up ? 1 : 0));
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

int MenuView::Layout() const
{
  return m_controller == REMOTE_UPRIGHT ? 0 : m_controller == REMOTE_SIDEWAYS ? 1 : -1;
}

// GameCube controller 1 is always there, so only the Wii's can be chosen.
bool MenuView::CanUseController() const
{
  return m_in_game && m_game_info.wii && m_controller != GAMECUBE_CONTROLLER;
}

static Settings::WiiController GetWiiController(int controller)
{
  return controller == REMOTE_UPRIGHT  ? Settings::WiiController::Upright :
         controller == REMOTE_SIDEWAYS ? Settings::WiiController::Sideways :
                                         Settings::WiiController::Nunchuk;
}

MenuView::Action MenuView::UseController()
{
  m_dirty = true;
  const Settings::WiiController controller = GetWiiController(m_controller);
  if (controller == m_wii_controller)
    return Action::None;
  m_wii_controller = controller;
  return Action::UseController;
}

void MenuView::ShowController(int controller)
{
  m_controller = controller;
  m_dropdown = false;
  // On the button that uses it, or else the list.
  m_spot = static_cast<int>(GetSpots(m_controller, CanUseController()).size()) -
           (CanUseController() ? 2 : 1);
  m_dirty = true;
}

// To the nearest place in that direction.
void MenuView::MoveSpot(int dx, int dy)
{
  const std::vector<Spot> spots = GetSpots(m_controller, CanUseController());
  int best = m_spot;
  int best_score = 1 << 30;
  for (int i = 0; i < static_cast<int>(spots.size()); ++i)
  {
    const int x = spots[i].x - spots[m_spot].x;
    const int y = spots[i].y - spots[m_spot].y;
    const int along = x * dx + y * dy;
    const int aside = std::abs(x * dy) + std::abs(y * dx);
    if (along <= 0 || aside > 3 * along)
      continue;
    if (along + 2 * aside < best_score)
    {
      best = i;
      best_score = along + 2 * aside;
    }
  }
  if (best != m_spot)
    m_dirty = true;
  m_spot = best;
}

void MenuView::StepControl(int delta)
{
  const Spot spot = GetSpots(m_controller, CanUseController())[m_spot];
  if (spot.kind == SpotKind::Remote)
  {
    int& choice = m_controls.remotes[Layout()][spot.button];
    const int count = Settings::NumRemoteChoices(spot.button);
    choice = (choice + delta + count) % count;
  }
  else if (spot.kind == SpotKind::Button)
  {
    int& choice = m_controls.gamecube.buttons[spot.button];
    // -1 is a mapping of the user's own, which the first step leaves.
    choice = choice < 0 ? 0 : (choice + delta + Settings::NUM_PAD_CHOICES) %
                                  Settings::NUM_PAD_CHOICES;
  }
  else
  {
    m_controls.gamecube.swapped = !m_controls.gamecube.swapped;
  }
  m_dirty = true;
}

MenuView::Action MenuView::FinishEdit(bool keep)
{
  m_editing = false;
  m_dirty = true;
  if (!keep)
  {
    m_controls = m_controls_before;
    return Action::None;
  }
  return m_controls == m_controls_before ? Action::None : Action::ChangeControls;
}

MenuView::Action MenuView::UpdateControls(const Input& input)
{
  if (m_dropdown)
  {
    const int row = std::clamp(m_dropdown_row + (input.down ? 1 : 0) - (input.up ? 1 : 0), 0,
                               NUM_CONTROLLERS - 1);
    if (row != m_dropdown_row)
      m_dirty = true;
    m_dropdown_row = row;
    if (input.accept)
    {
      ShowController(m_dropdown_row);
    }
    else if (input.back)
    {
      m_dropdown = false;
      m_dirty = true;
    }
    return Action::None;
  }

  const std::vector<Spot> spots = GetSpots(m_controller, CanUseController());
  const auto clear = [this](const Spot& spot) {
    int& choice = spot.kind == SpotKind::Remote ? m_controls.remotes[Layout()][spot.button] :
                                                  m_controls.gamecube.buttons[spot.button];
    choice = 0;
    m_dirty = true;
  };
  if (m_editing)
  {
    if (input.pan_left)
      StepControl(-1);
    if (input.pan_right)
      StepControl(1);
    if (input.rescan && IsClearable(spots[m_spot]))
      clear(spots[m_spot]);
    if (input.accept)
      return FinishEdit(true);
    if (input.back)
      return FinishEdit(false);
    return Action::None;
  }

  if (input.back)
    return Back();
  if (input.up)
    MoveSpot(0, -1);
  if (input.down)
    MoveSpot(0, 1);
  if (input.pan_left)
    MoveSpot(-1, 0);
  if (input.pan_right)
    MoveSpot(1, 0);
  const Settings::Controls before = m_controls;
  if (input.reset)
  {
    if (m_controller == GAMECUBE_CONTROLLER)
      m_controls.gamecube = {};
    else if (Layout() >= 0)
      m_controls.remotes[Layout()] = Settings::DEFAULT_REMOTE_CONTROLS[Layout()];
    m_dirty = true;
    return before == m_controls ? Action::None : Action::ChangeControls;
  }
  if (input.rescan && IsClearable(spots[m_spot]))
  {
    clear(spots[m_spot]);
    return before == m_controls ? Action::None : Action::ChangeControls;
  }
  if (input.accept)
  {
    const SpotKind kind = spots[m_spot].kind;
    m_dirty = true;
    if (kind == SpotKind::Use)
      return UseController();
    if (kind == SpotKind::Dropdown)
    {
      m_dropdown = true;
      m_dropdown_row = m_controller;
    }
    else if (IsChangeable(kind))
    {
      m_controls_before = m_controls;
      m_editing = true;
    }
  }
  return Action::None;
}

// A tap on a button highlights it, a second one edits it. The arrows change it right away.
MenuView::Action MenuView::TapControls(int x, int y)
{
  m_dirty = true;
  if (m_dropdown)
  {
    const int row = (y - DROPDOWN_LIST_Y - 2) / DROPDOWN_ROW_H;
    if (DROPDOWN_LIST.Contains(x, y) && row >= 0 && row < NUM_CONTROLLERS)
      ShowController(row);
    m_dropdown = false;
    return Action::None;
  }
  if (y >= FOOTER.y)
    return m_editing ? FinishEdit(false) : Back();

  const std::vector<Spot> spots = GetSpots(m_controller, CanUseController());
  const UI::Rect value_box = GetValueBox(m_controller);
  if (IsChangeable(spots[m_spot].kind) && VALUE_CARD.Contains(x, y) && y >= value_box.y - 6 &&
      (y < value_box.Bottom() + 6 || m_controller == GAMECUBE_CONTROLLER))
  {
    if (!m_editing)
      m_controls_before = m_controls;
    if (x < value_box.x + 8 || x >= value_box.Right() - 8)
    {
      StepControl(x < value_box.CenterX() ? -1 : 1);
      return m_editing ? Action::None : FinishEdit(true);
    }
    if (m_editing)
      return FinishEdit(true);
    m_editing = true;
    return Action::None;
  }

  // The Wii Remote's buttons are so close to each other that a finger touches several.
  constexpr int MARGIN = 4;
  int hit = -1;
  int hit_distance = 1 << 30;
  for (int i = 0; i < static_cast<int>(spots.size()); ++i)
  {
    const Spot& spot = spots[i];
    const int dx = x - spot.x;
    const int dy = y - spot.y;
    const int distance = dx * dx + dy * dy;
    if (spot.radius > 0 ? distance <= (spot.radius + MARGIN) * (spot.radius + MARGIN) &&
                              distance < hit_distance :
                          (spot.kind == SpotKind::Dropdown ? DROPDOWN : spot.Box()).Contains(x, y))
    {
      hit = i;
      hit_distance = distance;
    }
  }
  if (hit < 0)
    return Action::None;

  const SpotKind kind = spots[hit].kind;
  if (m_editing)
  {
    // The next tap on the button leaves it again.
    const Action action = FinishEdit(true);
    m_spot = hit;
    return action;
  }
  const bool again = hit == m_spot;
  m_spot = hit;
  if (kind == SpotKind::Use)
    return UseController();
  if (kind == SpotKind::Dropdown)
  {
    m_dropdown = true;
    m_dropdown_row = m_controller;
  }
  else if (again && IsChangeable(kind))
  {
    m_controls_before = m_controls;
    m_editing = true;
  }
  return Action::None;
}

// The Wii Remote, with what isn't on the picture in boxes next to it.
void MenuView::DrawRemote(UI::Canvas& canvas)
{
  if (m_controller == REMOTE_SIDEWAYS)
    UI::DrawArtSideways(canvas, UI::Art::WiiRemote, SIDEWAYS_X, SIDEWAYS_Y);
  else
    UI::DrawArt(canvas, UI::Art::WiiRemote, UPRIGHT_X, UPRIGHT_Y);
  for (const Spot& spot : GetSpots(m_controller, false))
  {
    if (spot.kind != SpotKind::Remote || spot.width == 0)
      continue;
    const UI::Rect box = spot.Box();
    if (spot.button == Settings::REMOTE_B)
    {
      // The trigger, on the back.
      canvas.FillRoundedRect(box, 5, {240, 242, 246});
      canvas.DrawTextIn(box, spot.label, UI::Font::Strong, {0, 0, 0}, UI::Align::Center);
      continue;
    }
    canvas.FillRoundedRect(box, 6, NIGHT);
    const std::string_view name = spot.name;
    const size_t end = name.find('\n');
    if (end == std::string_view::npos)
    {
      canvas.DrawTextIn(box, name, UI::Font::Body, WHITE_TEXT, UI::Align::Center);
      continue;
    }
    canvas.DrawTextIn({box.x, box.y + 2, box.width, 15}, name.substr(0, end), UI::Font::Body,
                      WHITE_TEXT, UI::Align::Center);
    canvas.DrawTextIn({box.x, box.y + 17, box.width, 15}, name.substr(end + 1), UI::Font::Body,
                      WHITE_TEXT, UI::Align::Center);
  }
}

// The card on the right: the chosen button, and what it has on the 3DS.
void MenuView::DrawValue(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  const Spot spot = GetSpots(m_controller, CanUseController())[m_spot];
  canvas.FillRoundedRect(VALUE_CARD, 8, NAVY);
  if (CanUseController())
  {
    const UI::Rect box = USE_SPOT.Box();
    const bool is_used = m_wii_controller == GetWiiController(m_controller);
    canvas.FillRoundedRect(box, 6, is_used ? PLAY : NIGHT);
    if (spot.kind == SpotKind::Use)
      canvas.DrawRoundedFrame(box, 6, 2, CYAN);
    canvas.DrawTextIn({box.x, box.y + 4, box.width, 16}, is_used ? "Used in" : "Use Controller",
                      is_used ? Font::Strong : Font::Body, WHITE_TEXT, Align::Center);
    canvas.DrawTextIn({box.x, box.y + 20, box.width, 16}, is_used ? "this Game" : "in Game",
                      is_used ? Font::Strong : Font::Body, WHITE_TEXT, Align::Center);
  }

  const UI::Rect text_area{VALUE_CARD.x + 6, 60, VALUE_CARD.width - 12, 100};
  if (m_controller == REMOTE_NUNCHUK)
  {
    canvas.DrawParagraph(text_area, "The buttons can't be changed yet", Font::Body, SOFT_TEXT,
                         Align::Center);
    return;
  }
  if (spot.kind == SpotKind::Dropdown || spot.kind == SpotKind::Use)
  {
    canvas.DrawParagraph(text_area,
                         spot.kind == SpotKind::Dropdown ? "Choose a controller" :
                         m_wii_controller == GetWiiController(m_controller) ?
                                                           "The game has this controller" :
                                                           "Press A to use it in this game",
                         Font::Body, SOFT_TEXT, Align::Center);
    return;
  }

  const bool is_remote = spot.kind == SpotKind::Remote;
  const int middle = VALUE_CARD.CenterX();
  canvas.DrawTextIn({VALUE_CARD.x, is_remote ? 47 : 49, VALUE_CARD.width, 18},
                    is_remote ? "Wii:" : "GC:", Font::Title, SOFT_TEXT, Align::Center);
  const std::string_view label = spot.label;
  const int radius = is_remote ? 11 : 14;
  const int circle_y = is_remote ? 78 : 85;
  const UI::Color circle = is_remote    ? NAVY_BRIGHT :
                           label == "A" ? UI::Color{68, 212, 210} :
                           label == "B" ? UI::Color{210, 30, 50} :
                           label == "C" ? UI::Color{240, 180, 20} :
                                          NAVY_BRIGHT;
  canvas.FillCircle(middle, circle_y, radius, circle);
  canvas.DrawTextIn({middle - radius, circle_y - radius, 2 * radius + 1, 2 * radius + 1}, label,
                    Font::Strong, WHITE_TEXT, Align::Center);
  if (label.empty())
  {
    // Small arrows for the movements.
    const bool upright = spot.button != Settings::REMOTE_SHAKE_SIDEWAYS;
    const bool sideways = spot.button != Settings::REMOTE_SHAKE_UPRIGHT;
    for (int i = 0; i < 4; ++i)
    {
      if (upright)
      {
        canvas.FillRect({middle - i, circle_y - 8 + i, 2 * i + 1, 1}, WHITE_TEXT);
        canvas.FillRect({middle - i, circle_y + 8 - i, 2 * i + 1, 1}, WHITE_TEXT);
      }
      if (sideways)
      {
        canvas.FillRect({middle - 8 + i, circle_y - i, 1, 2 * i + 1}, WHITE_TEXT);
        canvas.FillRect({middle + 8 - i, circle_y - i, 1, 2 * i + 1}, WHITE_TEXT);
      }
    }
  }
  std::string name = spot.name;
  std::ranges::replace(name, '\n', ' ');
  const int room = VALUE_CARD.width - 4;
  const Font name_font = UI::GetTextWidth(name, Font::Title) < room  ? Font::Title :
                         UI::GetTextWidth(name, Font::Strong) < room ? Font::Strong :
                                                                       Font::Body;
  canvas.DrawTextIn({VALUE_CARD.x, is_remote ? 91 : 103, VALUE_CARD.width, is_remote ? 20 : 22},
                    name, name_font, WHITE_TEXT, Align::Center);
  canvas.FillRect({VALUE_CARD.x + 8, is_remote ? 114 : 130, VALUE_CARD.width - 16, 2}, NIGHT);
  canvas.DrawTextIn({VALUE_CARD.x, is_remote ? 118 : 140, VALUE_CARD.width, is_remote ? 18 : 20},
                    "3DS:", Font::Title, SOFT_TEXT, Align::Center);

  std::string value;
  if (is_remote)
  {
    const int choice = m_controls.remotes[Layout()][spot.button];
    value = spot.button == Settings::REMOTE_DPAD ? Settings::REMOTE_DPAD_NAMES[choice] :
                                                   Settings::REMOTE_CHOICE_NAMES[choice];
  }
  else if (spot.kind == SpotKind::Button)
  {
    const int choice = m_controls.gamecube.buttons[spot.button];
    value = choice < 0 ? "Custom" : Settings::PAD_CHOICE_NAMES[choice];
  }
  else if (spot.kind == SpotKind::DPad)
  {
    value = m_controls.gamecube.swapped ? "Circle Pad" : "D-Pad";
  }
  else if (spot.kind == SpotKind::Stick)
  {
    value = m_controls.gamecube.swapped ? "D-Pad" : "Circle Pad";
  }
  else
  {
    value = spot.kind == SpotKind::CStick ? "C-Stick" : "START";
  }
  const UI::Rect value_box = GetValueBox(m_controller);
  canvas.FillRoundedRect(value_box, 5, NIGHT);
  if (m_editing)
    canvas.DrawRoundedFrame(value_box, 5, 2, EDITED);
  canvas.DrawTextIn(value_box, value,
                    UI::GetTextWidth(value, Font::Strong) < value_box.width - 4 ? Font::Strong :
                                                                                  Font::Body,
                    WHITE_TEXT, Align::Center);
  if (!IsChangeable(spot.kind))
  {
    canvas.DrawTextIn({VALUE_CARD.x, 199, VALUE_CARD.width, 13}, "Can't be changed", Font::Small,
                      SOFT_TEXT, Align::Center);
    return;
  }
  const auto draw_arrow = [&](int tip_x, int direction) {
    const int center_y = value_box.CenterY();
    for (int i = 0; i < 9; ++i)
    {
      const float half = i * 0.9f;
      canvas.FillColumn(tip_x - direction * i, center_y - half,
                        center_y + static_cast<int>(half + 0.5f) + 1, CYAN);
    }
  };
  draw_arrow(value_box.x - 14, -1);
  draw_arrow(value_box.Right() + 13, 1);
}

void MenuView::DrawControls(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  canvas.FillRect(HEADER, NAVY);
  canvas.DrawTextIn(HEADER.Shrink(8, 0), "Controls", Font::Strong, WHITE_TEXT);

  const Spot spot = GetSpots(m_controller, CanUseController())[m_spot];
  canvas.FillRoundedRect(DROPDOWN, 6, NAVY);
  if (spot.kind == SpotKind::Dropdown)
    canvas.DrawRoundedFrame(DROPDOWN, 6, 2, CYAN);
  canvas.DrawTextIn(DROPDOWN.Shrink(6, 0), CONTROLLER_NAMES[m_controller], Font::Strong,
                    WHITE_TEXT);
  for (int y = 0; y < 7; ++y)
  {
    canvas.FillRect({DROPDOWN.Right() - 17 + y, DROPDOWN.CenterY() - 3 + y, 13 - 2 * y, 1}, CYAN);
  }

  canvas.FillRoundedRect(CONTROLLER_CARD, 8, NAVY);
  if (m_controller == GAMECUBE_CONTROLLER)
  {
    UI::DrawArt(canvas, UI::Art::GameCubeController, 106, 127);
    const UI::Rect z_box = GAMECUBE_SPOTS[6].Box();
    canvas.FillRoundedRect(z_box, 4, NAVY_BRIGHT);
    canvas.DrawRoundedFrame(z_box, 4, 1, WHITE_TEXT);
    canvas.DrawTextIn(z_box, "Z", Font::Strong, WHITE_TEXT, Align::Center);
  }
  else
  {
    DrawRemote(canvas);
  }
  const UI::Color mark = m_editing ? EDITED : CYAN;
  if (spot.radius > 0)
  {
    // The light Wii Remote needs a thinner ring, as its buttons are small.
    const bool is_remote = spot.kind == SpotKind::Remote;
    const int r = spot.radius + (is_remote ? 1 : 0);
    const UI::Rect ring{spot.x - r, spot.y - r, 2 * r + 1, 2 * r + 1};
    if (is_remote)
      canvas.DrawRoundedFrame(ring.Shrink(-1, -1), r + 1, 4, NIGHT);
    canvas.DrawRoundedFrame(ring, r, is_remote ? 2 : 3, mark);
  }
  else if (IsChangeable(spot.kind))
  {
    canvas.DrawRoundedFrame(spot.Box().Shrink(-2, -2), 6, 2, mark);
  }

  DrawValue(canvas);

  canvas.FillRect(FOOTER, NAVY);
  canvas.DrawTextIn(FOOTER.Shrink(4, 0),
                    m_editing                    ? "Left/Right: Change  A: Set  B: Cancel  X: Clear" :
                    m_dropdown                   ? "A: Choose   B: Close" :
                    spot.kind == SpotKind::Use   ? "A: Use   B: Back" :
                    m_controller == REMOTE_NUNCHUK ? "A: Choose   B: Back" :
                                                   "A: Set   B: Back   X: Clear   Y: Reset",
                    Font::Body, WHITE_TEXT);
  if (m_dropdown)
  {
    canvas.FillRoundedRect(DROPDOWN_LIST, 6, NAVY_BRIGHT);
    for (int i = 0; i < NUM_CONTROLLERS; ++i)
    {
      const UI::Rect row{DROPDOWN_LIST.x, DROPDOWN_LIST_Y + 2 + i * DROPDOWN_ROW_H,
                         DROPDOWN_LIST.width, DROPDOWN_ROW_H};
      if (i == m_dropdown_row)
        canvas.DrawRoundedFrame(row, 6, 2, CYAN);
      canvas.DrawTextIn(row.Shrink(8, 0), CONTROLLER_NAMES[i], Font::Strong, WHITE_TEXT);
    }
  }
}

const std::vector<std::uint32_t>& MenuView::Draw()
{
  m_canvas.resize(WIDTH * HEIGHT);
  UI::Canvas canvas(m_canvas.data(), WIDTH, HEIGHT);
  if (m_in_settings && m_page == PAGE_CONTROLS)
    DrawControls(canvas);
  else if (m_in_settings)
    DrawSettings(canvas);
  else if (m_in_game)
    DrawStatus(canvas);
  else
    DrawGameList(canvas);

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
  m_dirty = false;
  return m_pixels;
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

void MenuView::DrawSettings(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  canvas.FillRect(HEADER, NAVY);
  std::string title = m_page == PAGE_HOME ? "Settings" : PAGES[m_page].name;
  if (m_in_game)
    title = m_page == PAGE_HOME ? m_game_info.title : title + " - " + m_game_info.title;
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
    canvas.DrawTextIn({107, RESUME.y, 190, RESUME.height},
                      m_in_game ? "Resume Game" : "Back to Games", Font::Title, WHITE_TEXT);
    for (int i = 0; i < NUM_PAGES; ++i)
    {
      button(HOME_BUTTONS[i], i == m_category);
      canvas.DrawTextIn(HOME_BUTTONS[i].Shrink(8, 0),
                        i == PAGE_VIDEO_AUDIO ? "Video / Audio" : PAGES[i].name, Font::Title,
                        WHITE_TEXT);
    }
    canvas.FillRect(FOOTER, NAVY);
    canvas.DrawTextIn(FOOTER.Shrink(4, 0), m_in_game ? "A: Enter   B: Resume" : "A: Enter   B: Back", Font::Body, WHITE_TEXT);
    return;
  }

  // A category: the same layout as in the menu without a game.
  const Category& page = PAGES[m_page];
  const std::vector<int> rows = Rows(m_page);
  const int count = static_cast<int>(rows.size());
  bool on_clock = false;
  if (count == 0)
  {
    canvas.DrawTextIn({0, 90, WIDTH, 40}, m_in_game ? "Nothing to change while playing" : "Nothing to change yet", Font::Body, SOFT_TEXT,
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
    else if (option.kind == Kind::Button)
    {
      canvas.FillRoundedRect(box, 10, NAVY_BRIGHT);
      canvas.DrawTextIn(box, "Reset", Font::Body, WHITE_TEXT, Align::Center);
    }
    else if (option.kind == Kind::Clock)
    {
      const int percent = m_clocks[option.console];
      description = percent == 100 ? "Normal speed" : "Underclocked";
      canvas.FillRoundedRect(box, 10, NAVY_BRIGHT);
      // Without a game, A asks for a value with the keyboard.
      if (m_in_game)
      {
        canvas.DrawTextIn(box.Shrink(8, 0), "<", Font::Strong, WHITE_TEXT);
        canvas.DrawTextIn(box.Shrink(8, 0), ">", Font::Strong, WHITE_TEXT, Align::Right);
      }
      canvas.DrawTextIn(box, std::to_string(percent) + "%", Font::Body, WHITE_TEXT, Align::Center);
    }
    else
    {
      const int choice = m_choices[option.setting];
      const bool on = option.value == TOGGLE ? choice != 0 : choice == option.value;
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
                         count == 0 || (on_clock && m_in_game) ? "B: Back" :
                         on_clock                             ? "A: Type value    B: Back" :
                                                                "A: Select    B: Back";
  canvas.DrawTextIn({8, 203, 260, 17}, controls, Font::Body, WHITE_TEXT);
  const std::string hint = !m_notice.empty() ? m_notice :
                           on_clock          ? "Left/Right: 5%" :
                           m_in_game         ? "SELECT: Resume" :
                                               "SELECT: Games";
  canvas.DrawTextIn({8, 220, 260, 17}, hint, Font::Body, SOFT_TEXT);
  canvas.FillCircle(BUTTON_X, BUTTON_Y, BUTTON_R, NAVY_BRIGHT);
  canvas.DrawIcon(BUTTON_X, BUTTON_Y, UI::Icon::Back, UI::IconSize::Small, WHITE_TEXT);
  if (m_popup >= 0)
    DrawPopup(canvas);
}

void MenuView::DrawPopup(UI::Canvas& canvas)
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

void MenuView::DrawGameList(UI::Canvas& canvas)
{
  using UI::Align;
  using UI::Font;

  canvas.FillRect({0, 0, WIDTH, HEIGHT}, NIGHT);
  const int count = static_cast<int>(m_games.size());
  for (int i = 0; i < VISIBLE_GAMES && m_first + i < count; ++i)
  {
    const int game = m_first + i;
    const UI::Rect row{ROW_X, ROW_Y + i * ROW_PITCH, ROW_W, ROW_H};
    canvas.FillRoundedRect(row, 8, NAVY);
    if (game == m_cursor)
      canvas.DrawRoundedFrame(row, 8, 3, CYAN);
    std::string console = m_games[game].platform;
    if (console == "GC")
      console = "GameCube";
    else if (console == "DOL")
      console = "Homebrew";
    // A long name is cut off, never the console after it.
    const std::string suffix = " - " + console;
    const int room = row.width - 16 - UI::GetTextWidth(suffix, Font::Strong);
    canvas.DrawTextIn(row, UI::Shorten(m_games[game].title, Font::Strong, room) + suffix,
                      Font::Strong, WHITE_TEXT, Align::Center);
  }
  if (count == 0)
  {
    canvas.DrawTextIn({12, 40, 296, 20}, "No games found", Font::Title, WHITE_TEXT, Align::Center);
    canvas.DrawParagraph({12, 72, 296, 100},
                         "Copy your games to:\n" + m_games_dir + "\nThen press X.", Font::Body,
                         SOFT_TEXT, Align::Center);
  }
  if (count > VISIBLE_GAMES)
  {
    const int track = VISIBLE_GAMES * ROW_PITCH - (ROW_PITCH - ROW_H);
    const int height = std::max(track * VISIBLE_GAMES / count, 8);
    canvas.FillRect({314, ROW_Y + (track - height) * m_first / (count - VISIBLE_GAMES), 3, height},
                    NAVY_BRIGHT);
  }

  canvas.FillRect({0, 189, WIDTH, 51}, NAVY);
  canvas.DrawTextIn({8, 190, 304, 17}, count ? "A: Play   X: Rescan   START: Exit" :
                                               "X: Rescan   START: Exit",
                    Font::Strong, WHITE_TEXT);
  canvas.DrawTextIn({8, 207, 304, 17}, "SELECT: Settings", Font::Strong, WHITE_TEXT);
  canvas.DrawTextIn({8, 225, 304, 13}, "This is a joke. No harm comes to your console.",
                    Font::Small, SOFT_TEXT, Align::Center);
}
}  // namespace Dolphin3DS
