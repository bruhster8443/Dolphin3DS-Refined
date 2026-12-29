// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "Dolphin3DS/Settings.h"
#include "Dolphin3DS/UI/Canvas.h"

// The bottom screen: the menu with the game list and the settings, and while a game runs its
// status panel and the settings that can be changed then.
// Layout, drawing and input handling only, without libctru, so that it can be tried on a PC.
namespace Dolphin3DS
{
class MenuView
{
public:
  static constexpr int WIDTH = 320;
  static constexpr int HEIGHT = 240;
  // The categories of the settings, and the settings that are chosen with switches or selectors.
  enum Page
  {
    PAGE_HOME = -1,  // the list of categories
    PAGE_CPU,
    PAGE_VIDEO_AUDIO,
    PAGE_EMULATOR,
    PAGE_CONTROLS,
    NUM_PAGES,
  };
  // The GameCube buttons that can be given to a button of the 3DS.
  static constexpr int NUM_GC_BUTTONS = 7;  // A, B, X, Y, L, R, Z
  enum Setting
  {
    CPU_CORE,
    RENDERER,
    DUAL_CORE,
    AUDIO,      // 0 = off, 1 = on
    FRAMESKIP,  // 0 = off, 1 to 3 frames, 4 = auto
    SCREEN_SIZE,  // 0 = 4:3, 1 = stretched
    VI_SKIP,      // 0 = off, 1 = on
    BOTTOM_SCREEN,  // while a game runs: 0 = black, 1 = shows the status
    FAST_SQRT,      // 0 = off, 1 = on
    FAST_PHYSICS,   // 0 = off, 1 = on
    NUM_SETTINGS,
  };

  struct Game
  {
    std::string title;
    std::string platform;
  };

  // The running game, as shown in its status panel.
  struct GameInfo
  {
    std::string title;
    std::string console;  // e.g. "GameCube - USA"
    std::string game_id;
    bool wii = false;
  };

  // Negative: not known yet.
  struct Stats
  {
    double fps = -1;
    double speed = -1;  // percent
    double refresh_rate = -1;  // the console's video interrupts per second at full speed
    std::string boost;    // "Off", "On 23%" and the like
    std::string message;  // what Dolphin is doing, or what is wrong; may be empty
  };

  struct Input
  {
    bool pan_left = false;  // D-Pad or Circle Pad, for the picture of the controller
    bool pan_right = false;
    bool reset = false;     // Y
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool accept = false;     // A
    bool back = false;       // B
    bool rescan = false;     // X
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
    ChangeSetting,  // Choice(EditedSetting()) has a new value
    ChangeClock,    // Clock(EditedClock()) has a new value
    TypeClock,      // ask for a new value of Clock(EditedClock())
    ResetDefaults,  // put every setting back and tell the menu the new values
    OpenSettings,   // in a game: pause it
    CloseSettings,  // in a game: let it go on
    ToggleBoost,
    ChangeControls,  // Controls() has new values
    UseController,   // in a Wii game: it gets WiiController()
  };

  void SetGames(std::vector<Game> games, std::string games_dir);
  // Shows the status panel of a running game instead of the menu, until LeaveGame().
  void EnterGame(GameInfo game);
  void LeaveGame();
  void SetStats(const Stats& stats);
  bool InGameSettings() const { return m_in_game && m_in_settings; }
  void SetChoice(int setting, int choice) { m_choices[setting] = choice; }
  int Choice(int setting) const { return m_choices[setting]; }
  int EditedSetting() const { return m_edited_setting; }
  // console: 0 = GameCube, 1 = Wii
  void SetClock(int console, int percent);
  int Clock(int console) const { return m_clocks[console]; }
  int EditedClock() const { return m_edited_clock; }
  // A line in the settings, until the next input.
  void SetNotice(std::string notice);
  int Cursor() const { return m_cursor; }
  void SetCursor(int cursor)
  {
    m_cursor = 0;
    m_first = 0;
    MoveCursor(cursor);
  }
  // The selector's list of choices is over the settings.
  bool IsChoosing() const { return m_popup >= 0; }
  // Call when the menu gets the screen back: it forgets a touch in progress, waits for the screen
  // to be let go, and draws everything again.
  void Resume()
  {
    m_wait_for_release = true;
    m_was_touching = false;
    m_dirty = true;
  }

  void SetControls(const Settings::Controls& controls) { m_controls = controls; }
  const Settings::Controls& Controls() const { return m_controls; }
  // What the running Wii game has.
  void SetWiiController(Settings::WiiController controller) { m_wii_controller = controller; }
  Settings::WiiController WiiController() const { return m_wii_controller; }

  // Call once per frame. NeedsRedraw() tells whether anything on the screen changed.
  Action Update(const Input& input);
  bool NeedsRedraw() const { return m_dirty; }
  // Returns WIDTH * HEIGHT pixels as 0xRRGGBB, row by row from the top.
  const std::vector<std::uint32_t>& Draw();

private:
  void MoveCursor(int delta);
  void ScrollToCursor();
  void Drag(int y);
  void ShowSettings(bool show);
  void ShowPage(int page);
  Action Back();
  // The settings of the page that are on offer now: in a game, not all of them are.
  std::vector<int> Rows(int page) const;
  Action StepClock(int console, int delta);
  Action TapGame(int x, int y);
  Action MoveHome(const Input& input);
  Action EnterHomeItem();
  void DrawGameList(UI::Canvas& canvas);
  // The remote's layout for the shown controller, or -1.
  int Layout() const;
  bool CanUseController() const;
  Action UseController();
  void ShowController(int controller);
  Action UpdateControls(const Input& input);
  Action TapControls(int x, int y);
  void MoveSpot(int dx, int dy);
  void StepControl(int delta);
  Action FinishEdit(bool keep);
  void DrawControls(UI::Canvas& canvas);
  void DrawRemote(UI::Canvas& canvas);
  void DrawValue(UI::Canvas& canvas);
  void DrawStatus(UI::Canvas& canvas);
  void DrawSettings(UI::Canvas& canvas);
  void DrawPopup(UI::Canvas& canvas);
  void MoveRow(int delta);
  Action Tap(int x, int y);
  Action Select(int row);
  Action SetSelected(int setting, int value);
  Action Pick(int choice);
  Action TapPopup(int x, int y);
  void ClosePopup();

  bool m_in_game = false;
  GameInfo m_game_info;
  Stats m_stats;

  std::vector<Game> m_games;
  std::string m_games_dir;
  int m_cursor = 0;
  int m_first = 0;  // first game on the screen

  bool m_in_settings = false;
  int m_page = PAGE_HOME;
  int m_category = 0;  // the cursor in the list of categories; -1 = the button above them
  int m_edited_setting = 0;
  int m_row = 0;
  int m_first_row = 0;  // first setting on the screen
  Settings::Controls m_controls;
  Settings::Controls m_controls_before;  // to undo the button being edited
  Settings::WiiController m_wii_controller = Settings::WiiController::Nunchuk;
  int m_controller = 0;                    // the shown one in the list of controllers
  int m_dropdown_row = 0;
  int m_spot = 0;                          // the highlighted place on the controller
  bool m_editing = false;
  bool m_dropdown = false;  // the list of controllers is open
  int m_popup = -1;     // the row whose selector is open, or -1
  int m_popup_row = 0;  // the cursor in its choices
  std::array<int, 2> m_clocks{100, 100};
  int m_edited_clock = 0;
  std::string m_notice;
  std::array<int, NUM_SETTINGS> m_choices{};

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
  std::vector<std::uint16_t> m_canvas;  // for Draw()
};
}  // namespace Dolphin3DS
