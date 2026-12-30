// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/Menu.h"

#include <array>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

#include "Common/CTR/CTRInclude.h"
#include "Common/Logging/Log.h"
#include "Common/StringUtil.h"
#include "Dolphin3DS/BusyScreen.h"
#include "Dolphin3DS/Display.h"
#include "Dolphin3DS/Fatal.h"
#include "Dolphin3DS/LogFile.h"
#include "Dolphin3DS/Settings.h"
#include "Dolphin3DS/Storage.h"
#include "Dolphin3DS/TopView.h"
#include "Dolphin3DS/UI/Theme.h"

namespace Dolphin3DS::Menu
{
namespace
{
using Display::Screen;

// The path of the game that was started last, to select it again.
std::string s_last_game;

// Keeps the top screen on the highlighted game. The box art is read from the SD card only once the
// cursor has rested on a game, so that scrolling through the list stays smooth.
class TopScreen
{
public:
  // After the list of games has changed, or something else drew on the screen.
  void Forget() { m_game = -1; }

  void Update(const std::vector<GameList::Entry>& games, int cursor)
  {
    constexpr int ART_DELAY_FRAMES = 10;
    const int game = games.empty() ? -2 : cursor;
    if (game != m_game)
    {
      m_game = game;
      m_wait = ART_DELAY_FRAMES;
      if (game < 0)
        m_view.SetGame({});
      else
        SetGame(games[game]);
    }
    else if (m_wait > 0 && --m_wait == 0 && game >= 0)
    {
      LoadArt(games[game]);
    }
    if (m_view.NeedsRedraw())
      Draw(Display::Picture(Screen::Top).GetCanvas());
  }

  void SetGame(const GameList::Entry& entry)
  {
    m_view.SetGame({entry.title, entry.platform, entry.country, entry.game_id});
  }

  void LoadArt(const GameList::Entry& entry)
  {
    GameList::Art art;
    if (GameList::LoadArt(entry, &art))
      m_view.SetArt(art.rgba.data(), art.width, art.height);
  }

  void Draw(UI::Canvas& canvas) { m_view.Draw(canvas); }

private:
  TopView m_view;
  int m_game = -1;  // the game shown; -1 = none yet, -2 = the list is empty
  int m_wait = 0;
};

void DrawView()
{
  const std::vector<std::uint32_t>& pixels = View().Draw();
  Display::Picture(Screen::Bottom).GetCanvas().CopyRgb(pixels.data());
}

// Asks for a CPU clock with the system's software keyboard. Returns nothing if the player cancels,
// and sets *failed if the keyboard didn't work.
std::optional<int> AskForCPUClock(bool wii, int current, bool* failed)
{
  SwkbdState keyboard;
  swkbdInit(&keyboard, SWKBD_TYPE_NUMPAD, 2, 3);
  char hint[64];
  std::snprintf(hint, sizeof(hint), "%s CPU clock %d-%d%%, now %d%%", wii ? "Wii" : "GC",
                Settings::MIN_CPU_CLOCK, Settings::MAX_CPU_CLOCK, current);
  swkbdSetHintText(&keyboard, hint);
  swkbdSetValidation(&keyboard, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);

  char text[16] = {};
  const SwkbdButton button = swkbdInputText(&keyboard, text, sizeof(text));
  *failed = button == SWKBD_BUTTON_NONE && swkbdGetResult(&keyboard) < 0;
  if (*failed)
    WARN_LOG_FMT(COMMON, "Software keyboard failed: {}", int(swkbdGetResult(&keyboard)));
  if (button != SWKBD_BUTTON_CONFIRM)
    return std::nullopt;

  int value = 0;
  if (!TryParse(text, &value, 10))
    return std::nullopt;
  return value;
}

void LoadSettings(MenuView* menu)
{
  using Menu = MenuView;
  menu->SetChoice(Menu::CPU_CORE, static_cast<int>(Settings::GetGameCode()));
  menu->SetChoice(Menu::RENDERER, static_cast<int>(Settings::GetGraphics()));
  menu->SetChoice(Menu::DUAL_CORE, static_cast<int>(Settings::GetTwoCores()));
  menu->SetChoice(Menu::AUDIO, Settings::GetAudio());
  menu->SetChoice(Menu::FRAMESKIP, Settings::GetFrameskip());
  menu->SetChoice(Menu::SCREEN_SIZE, Settings::GetStretched());
  menu->SetChoice(Menu::VI_SKIP, Settings::GetVISkip());
  menu->SetChoice(Menu::FAST_SQRT, Settings::GetFastSquareRoot());
  menu->SetChoice(Menu::FAST_PHYSICS, Settings::GetFastPhysics());
  menu->SetChoice(Menu::BOTTOM_SCREEN, Settings::GetBottomScreen());
  menu->SetControls(Settings::GetControls());
  menu->SetClock(0, Settings::GetCPUClock(false));
  menu->SetClock(1, Settings::GetCPUClock(true));
}

std::optional<UI::Input::Point> GetTouch()
{
  if ((hidKeysHeld() & KEY_TOUCH) == 0)
    return std::nullopt;
  touchPosition touch;
  hidTouchRead(&touch);
  return UI::Input::Point{touch.px, touch.py};
}

// Waits for the next frame, and reads the buttons. Returns false if Dolphin3DS has to end.
bool WaitForInput()
{
  while (aptMainLoop())
  {
    gspWaitForVBlank();
    // (The error screen is up, and waits for START itself.)
    if (Fatal::InProgress())
      continue;
    hidScanInput();
    return true;
  }
  return false;
}

class MainMenu
{
public:
  std::optional<GameList::Entry> Run()
  {
    // (It was closed while a game was running.)
    if (aptShouldClose())
      return std::nullopt;

    hidSetRepeatParameters(18, 5);
    MenuView& view = View();
    FindGames();
    LoadSettings(&view);
    LogFile::DeleteOldFile();
    while (WaitForInput())
    {
      if ((hidKeysDown() & KEY_START) != 0)
        return std::nullopt;

      switch (view.Update(ReadInput()))
      {
      case MenuView::Action::Play:
      {
        GameList::Entry& game = m_games[view.Cursor()];
        if (game.platform == "?")
        {
          ShowError("This file can't be read",
                    "Dolphin doesn't know its format, or a part of it is missing.", {"B", "Back"},
                    KEY_B);
          view.Resume();
          break;
        }
        s_last_game = game.path;
        return std::move(game);
      }
      case MenuView::Action::Rescan:
        FindGames();
        break;
      case MenuView::Action::ChangeSetting:
        SaveChange(view);
        break;
      case MenuView::Action::ResetDefaults:
        Settings::ResetToDefaults();
        LoadSettings(&view);
        view.SetNotice("Settings reset");
        break;
      case MenuView::Action::ChangeClock:
        Settings::SetCPUClock(view.EditedClock() == 1, view.Clock(view.EditedClock()));
        Settings::Save();
        break;
      case MenuView::Action::TypeClock:
      {
        const int console = view.EditedClock();
        bool failed = false;
        const auto value = AskForCPUClock(console == 1, view.Clock(console), &failed);
        if (value)
        {
          view.SetClock(console, *value);
          Settings::SetCPUClock(console == 1, view.Clock(console));
          Settings::Save();
        }
        if (failed)
          view.SetNotice("No keyboard: use Left/Right");
        // A button still held from the keyboard mustn't count as a new press.
        hidScanInput();
        // The keyboard drew over both screens.
        view.Resume();
        m_top.Forget();
        break;
      }
      case MenuView::Action::OpenSettings:
      case MenuView::Action::CloseSettings:
      case MenuView::Action::ChangeControls:
        Settings::SetControls(view.Controls());
        Settings::Save();
        break;
      case MenuView::Action::UseController:  // only in a game
      case MenuView::Action::ToggleBoost:
      case MenuView::Action::None:
        break;
      }
      if (view.NeedsRedraw())
        DrawView();
      m_top.Update(m_games, view.Cursor());
    }
    return std::nullopt;
  }

private:
  void FindGames()
  {
    MenuView& view = View();
    const std::string selected =
        m_games.empty() ? s_last_game : m_games[view.Cursor()].path;
    m_games.clear();
    ShowWelcome();
    {
      BusyScreen screen("Looking for games", BusyScreen::Appears::Later);
      m_games = GameList::Scan(Settings::GamesDir(),
                               [&screen](const std::string& name) { screen.SetStep(name); });
    }
    std::vector<MenuView::Game> list;
    int cursor = 0;
    for (const GameList::Entry& game : m_games)
    {
      if (game.path == selected)
        cursor = static_cast<int>(list.size());
      list.push_back({game.title, game.platform});
    }
    view.SetGames(std::move(list), std::string(Storage::GetVisiblePath(Settings::GamesDir())));
    view.SetCursor(cursor);
    view.Resume();
    m_top.Forget();
  }

  std::vector<GameList::Entry> m_games;
  TopScreen m_top;
};
}  // namespace

MenuView& View()
{
  static MenuView view;
  return view;
}

MenuView::Input ReadInput()
{
  MenuView::Input input;
  const u32 down = hidKeysDown();
  const u32 repeat = hidKeysDownRepeat();
  input.up = repeat & KEY_UP;
  input.down = repeat & KEY_DOWN;
  // The D-Pad only: a Circle Pad pushed not quite straight up mustn't change a value.
  input.left = down & KEY_DLEFT;
  input.right = down & KEY_DRIGHT;
  input.accept = down & KEY_A;
  input.back = down & KEY_B;
  input.rescan = down & KEY_X;
  input.reset = down & KEY_Y;
  input.pan_left = repeat & KEY_LEFT;
  input.pan_right = repeat & KEY_RIGHT;
  input.open_settings = down & KEY_SELECT;
  input.touching = hidKeysHeld() & KEY_TOUCH;
  if (input.touching)
  {
    touchPosition touch;
    hidTouchRead(&touch);
    input.x = touch.px;
    input.y = touch.py;
  }
  return input;
}

void SaveChange(const MenuView& menu)
{
  using Menu = MenuView;
  const int choice = menu.Choice(menu.EditedSetting());
  switch (menu.EditedSetting())
  {
  case Menu::CPU_CORE:
    Settings::SetGameCode(static_cast<Settings::GameCode>(choice));
    break;
  case Menu::RENDERER:
    Settings::SetGraphics(static_cast<Settings::Graphics>(choice));
    break;
  case Menu::DUAL_CORE:
    Settings::SetTwoCores(static_cast<Settings::TwoCores>(choice));
    break;
  case Menu::AUDIO:
    Settings::SetAudio(choice != 0);
    break;
  case Menu::FRAMESKIP:
    Settings::SetFrameskip(choice);
    break;
  case Menu::SCREEN_SIZE:
    Settings::SetStretched(choice != 0);
    break;
  case Menu::BOTTOM_SCREEN:
    Settings::SetBottomScreen(choice != 0);
    break;
  case Menu::VI_SKIP:
    Settings::SetVISkip(choice != 0);
    break;
  case Menu::FAST_SQRT:
    Settings::SetFastSquareRoot(choice != 0);
    break;
  case Menu::FAST_PHYSICS:
    Settings::SetFastPhysics(choice != 0);
    break;
  }
  Settings::Save();
}

std::optional<GameList::Entry> ChooseGame()
{
  // (The top screen's pictures are freed again before the game starts.)
  return std::make_unique<MainMenu>()->Run();
}

void SetLastGame(std::string path)
{
  s_last_game = std::move(path);
}

void DrawGamePage(UI::Canvas& canvas, const GameList::Entry& game)
{
  const auto screen = std::make_unique<TopScreen>();
  screen->SetGame(game);
  screen->LoadArt(game);
  screen->Draw(canvas);
}

void ShowWelcome()
{
  const auto screen = std::make_unique<TopScreen>();
  screen->Draw(Display::Picture(Screen::Top).GetCanvas());
}

void ShowGame(const GameList::Entry& game)
{
  DrawGamePage(Display::Picture(Screen::Top).GetCanvas(), game);
}

std::optional<size_t> Ask(const UI::Message& message, std::span<const u32> keys)
{
  UI::DrawMessage(Display::Picture(Screen::Bottom).GetCanvas(), message);
  while (WaitForInput())
  {
    const u32 keys_down = hidKeysDown();
    for (size_t i = 0; i < keys.size(); ++i)
    {
      if ((keys_down & keys[i]) != 0)
        return i;
    }
    if ((keys_down & KEY_TOUCH) == 0)
      continue;
    const UI::Input::Point touch = *GetTouch();
    if (const std::optional<size_t> button = UI::FindMessageButton(message, touch.x, touch.y))
      return button;
  }
  return std::nullopt;
}

void ShowError(std::string_view title, std::string_view text, UI::ButtonName button, u32 key)
{
  Ask({.icon = UI::Icon::Warning,
       .color = UI::Theme::WARNING,
       .title = title,
       .text = text,
       .details = {},
       .buttons = {&button, 1}},
      {&key, 1});
}
}  // namespace Dolphin3DS::Menu
