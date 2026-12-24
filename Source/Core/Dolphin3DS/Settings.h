// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <string>

// Where Dolphin3DS keeps its files, and the defaults it writes on first run.
//
// Dolphin3DS ships as a CIA. Dolphin's support files (Data/Sys) are embedded in its RomFS and read
// in place from romfs:/Sys/. The SD card folder holds only the user's data:
//
//   sdmc:/3ds/Dolphin/Games/            .iso/.gcm/.rvz/.gcz/.ciso/.wia/.wbfs/.dol/.elf files
//   sdmc:/3ds/Dolphin/Covers/           box art for the menu: <game ID>.png or <file name>.png
//   sdmc:/3ds/Dolphin/Config/           Dolphin.ini, controller settings, GameSettings/
//   sdmc:/3ds/Dolphin/Saves/            GC/ (memory cards), Wii/ (NAND), States/ (save states)
//   sdmc:/3ds/Dolphin/Cache/            rebuilt when needed, safe to delete
//   sdmc:/3ds/Dolphin/Load/             mods: Riivolution/, Textures/, GraphicMods/ ...
namespace Dolphin3DS::Settings
{
// The range of the virtual CPU's clock, in percent of the real console's. Below 100, the emulated
// CPU does less work in each frame, which is less work for the 3DS as well.
constexpr int MIN_CPU_CLOCK = 10;
constexpr int MAX_CPU_CLOCK = 100;

std::string RootDir();
// romfs:/Sys/ normally; sdmc:/3ds/Dolphin/Sys/ if the CIA was built without RomFS.
std::string SysDir();
bool SysIsBundled();
std::string UserDir();
std::string GamesDir();
std::string CoversDir();
std::string ConfigDir();
std::string SavesDir();
std::string CacheDir();
std::string LoadDir();

// Call right after UICommon::SetUserDirectory(UserDir()). Points Dolphin's user folders at the
// layout above.
void ApplyUserLayout();

// Starts a fresh Cache/Logs/dolphin.log. Call before UICommon::Init(), which opens it.
void PrepareLogFile();
// Call after UICommon::Init(): Dolphin's warnings and errors, panic alerts included, go to the log
// file, so a crash can be reported with the messages that led up to it.
void EnableLogFile();

// Creates the folders above. Returns false (with a message) if the Sys files can't be found.
bool EnsureDirectories(std::string* error);

// Call after UICommon::Init(). Writes 3DS-appropriate settings the first time Dolphin3DS runs
// (interpreter CPU core, HLE audio, software renderer, NDSP audio, a 3DS GameCube pad profile).
void ApplyFirstRunDefaults();

// The CPU core: 0 = JIT, 1 = JIT that doesn't rely on how games use registers (slower, in case a
// game misbehaves), 2 = cached interpreter, 3 = interpreter.
int GetCPUChoice();
void SetCPUChoice(int choice);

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

// Puts everything in the settings menu back. The controls stay.
void ResetToDefaults();

// The renderer: 0 = 3DS GPU, 1 = 3DS GPU with the vertices on the CPU (slower, in case something
// looks wrong), 2 = software.
int GetRendererChoice();
void SetRendererChoice(int choice);

// How the game and the video thread share the two cores: 0 = at the same time for all games, and
// the game may start its next frame while the last one is still being drawn, 1 = it waits for the
// video thread at the end of each frame, 2 = at the same time only for the games that Dolphin's own
// game settings allow it for.
int GetDualCoreChoice();
void SetDualCoreChoice(int choice);
}  // namespace Dolphin3DS::Settings
