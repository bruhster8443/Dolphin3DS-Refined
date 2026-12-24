// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <functional>
#include <string>

#include "Common/CTR/CTRInclude.h"

// The bottom screen's text console, shared by the menus, Dolphin's log messages and the error
// screen. Dolphin logs from many threads, so every write goes through here.
//
namespace Dolphin3DS::BottomScreen
{
constexpr int COLUMNS = 40;

// `console` is the full-screen bottom console, already set up with consoleInit().
void Initialize(PrintConsole* console);

// Replaces Dolphin's console log listener. Lines are shortened to fit (no time stamp or source
// file), the game's own debug output (OSREPORT) is left out, and repeats are counted instead of
// printed. Everything still goes to Cache/Logs/dolphin.log.
void InstallLogListener();

// Text for the screen.
void Print(const std::string& text);

// While hidden, nothing is printed: the menu draws on the bottom screen itself. Before showing the
// screen again, set the console up with consoleInit().
void SetHidden(bool hidden);

// Runs `draw` if the screen is hidden from the console. The error screen can't come up in between
// and then be painted over.
void DrawWhileHidden(const std::function<void()>& draw);

// Clears the whole screen, shows `text` and ignores all later output, so nothing draws over it.
void ShowFinalScreen(const std::string& text);
}  // namespace Dolphin3DS::BottomScreen
