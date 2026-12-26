// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <string>

// Where Dolphin3DS keeps its files, and its settings.
//
// Dolphin's own files (Data/Sys) are in the CIA's RomFS and are read from there, romfs:/Sys/. The
// folder on the SD card only has the user's data:
//
//   sdmc:/3ds/Dolphin/Games/   .iso/.gcm/.rvz/.gcz/.ciso/.wia/.wbfs/.dol/.elf files
//   sdmc:/3ds/Dolphin/Covers/           box art for the menu: <game ID>.png or <file name>.png
//   sdmc:/3ds/Dolphin/Config/  Dolphin.ini and the controls. The user can add GameSettings/ with
//                              other settings for single games.
//   sdmc:/3ds/Dolphin/Saves/   GC/ (memory cards), Wii/ (the Wii's memory)
//   sdmc:/3ds/Dolphin/Cache/   made again when needed, safe to delete
//
// Dolphin has more folders than that, which it would only use for things that Dolphin3DS can't do
// (yet). They have a place in here as well, but aren't created (see also
// Storage::RemoveUnusedFolders()).
namespace Dolphin3DS::Settings
{
std::string RootDir();
std::string UserDir();
std::string GamesDir();
std::string ConfigDir();
std::string SavesDir();
std::string CacheDir();
std::string LoadDir();

// Call right after UICommon::SetUserDirectory(UserDir()). Points Dolphin's user folders at the
// layout above.
void ApplyUserLayout();

// Creates the folders above. Returns false (with a message) if one can't be created.
bool EnsureDirectories(std::string* error);

// Call after UICommon::Init(). Writes settings that suit the 3DS, and the controls, when Dolphin3DS
// runs for the first time.
void ApplyDefaultsOnce();
// The same again, for the user.
void RestoreDefaults();

// The settings on the settings page. They only get written to the SD card by Save(), as that takes
// a moment.
void Save();

enum class GameCode
{
  Jit,
  CompatibleJit,  // Doesn't rely on how games use registers: slower, in case a game misbehaves.
  CachedInterpreter,
  Interpreter,
};
GameCode GetGameCode();
void SetGameCode(GameCode game_code);

enum class Graphics
{
  Gpu,
  CompatibleGpu,  // The CPU does the work for the vertices: slower, in case something looks wrong.
  Software,
};
Graphics GetGraphics();
void SetGraphics(Graphics graphics);

// Whether the game and the video thread run at the same time, each on a core.
enum class TwoCores
{
  Always,    // The game may start its next frame while the last one is still being drawn.
  InStep,    // It waits for the video thread at the end of each frame.
  IfStable,  // Only for the games that Dolphin's own game settings allow it for.
};
TwoCores GetTwoCores();
void SetTwoCores(TwoCores two_cores);

// Whether the bottom screen says what takes the time while a game runs.
bool ShowsDetails();
void SetShowsDetails(bool shows_details);

// The range of the virtual CPU's clock, in percent of the real console's.
constexpr int MIN_CPU_CLOCK = 10;
constexpr int MAX_CPU_CLOCK = 100;

std::string CoversDir();

// None of these save: call Save() afterwards.
// The virtual CPU clock in percent, kept separately for GameCube and Wii games.
int GetCPUClock(bool wii);
void SetCPUClock(bool wii, int percent);
// Call before booting a game. At 100, Dolphin's settings for the game stay as they are: some games
// come with a clock of their own.
void ApplyCPUClock(bool wii);
// The clock that the booted game runs at, in percent.
int ActiveCPUClock();

// Sound on or off.
bool GetAudio();
void SetAudio(bool on);

// Frames left out after each drawn one: 0 = none, 1 to 3 = always that many, FRAMESKIP_AUTO = up
// to 3, only while drawing holds the game back.
constexpr int FRAMESKIP_AUTO = 4;
int GetFrameskip();
void SetFrameskip(int choice);
// Call before booting a game.
void ApplyFrameskip();

// The picture's shape on the top screen: 4:3 with black sides, or stretched over all of it.
bool GetStretched();
void SetStretched(bool stretched);
// Call before booting a game.
void ApplyScreenSize();

// Dolphin's VI Skip hack: no video interrupts while the emulation is behind.
bool GetVISkip();
void SetVISkip(bool on);

// Whether the bottom screen shows the status while a game runs, or stays black.
bool GetBottomScreen();
void SetBottomScreen(bool on);

// What GameCube controller 1 has on the 3DS. A choice is one of PAD_CHOICE_NAMES, or -1 for a
// mapping that the user has written into GCPadNew.ini.
constexpr int NUM_PAD_CHOICES = 10;
constexpr const char* PAD_CHOICE_NAMES[NUM_PAD_CHOICES] = {"None", "A", "B", "X", "Y",
                                                           "L",    "R", "ZL", "ZR", "ZL / ZR"};
struct GCControls
{
  std::array<int, 7> buttons{1, 2, 3, 4, 5, 6, 9};  // A, B, X, Y, L, R, Z
  bool swapped = false;  // the D-Pad moves the stick, and the Circle Pad is the D-Pad
  bool operator==(const GCControls&) const = default;
};
GCControls GetControls();
// Like the settings above, this needs Save().
void SetControls(const GCControls& controls);

// Puts everything in the settings menu back and saves. The controls stay.
void ResetToDefaults();

}  // namespace Dolphin3DS::Settings
