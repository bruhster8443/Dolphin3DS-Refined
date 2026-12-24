// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/BottomScreen.h"

#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

#include "Common/Logging/Log.h"
#include "Common/Logging/LogManager.h"

namespace Dolphin3DS::BottomScreen
{
namespace
{
constexpr size_t MAX_LOG_LINE = 3 * COLUMNS;

// Recursive: running out of memory while printing brings up the error screen on the same thread.
std::recursive_mutex s_lock;
PrintConsole* s_full = nullptr;
bool s_frozen = false;
bool s_hidden = false;

std::string s_last_log_line;
unsigned s_log_repeats = 0;

void Write(PrintConsole* console, std::string_view text)
{
  if (s_hidden)
    return;
  consoleSelect(console);
  std::fwrite(text.data(), 1, text.size(), stdout);
  gfxFlushBuffers();
}

void FlushRepeatsLocked()
{
  if (s_log_repeats == 0)
    return;
  char line[48];
  std::snprintf(line, sizeof(line), "\x1b[90m  (repeated %u more times)\x1b[0m\n", s_log_repeats);
  s_log_repeats = 0;
  Write(s_full, line);
}

class ScreenLogListener final : public Common::Log::LogListener
{
public:
  void Log(Common::Log::LogLevel level, const char* raw) override
  {
    // LogManager formats "MM:SS:mmm Source/File.cpp:123 E[TYPE]: message\n". Keep the type and
    // the message; leave anything else as it is.
    std::string_view text(raw);
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
      text.remove_suffix(1);
    std::string_view type;
    const size_t close = text.find("]: ");
    const size_t open = close == text.npos ? text.npos : text.rfind('[', close);
    if (open != text.npos && open >= 1)
    {
      type = text.substr(open + 1, close - open - 1);
      text.remove_prefix(close + 3);
    }
    // The game's own debug output, every file it opens, the JIT's profile, what a picture is made
    // of and what happened when: plentiful, and only of use in the log.
    if (type.starts_with("OSREPORT") || type == "FileMon" || text.starts_with("Profile: ") ||
        text.starts_with("Picture: ") || text.starts_with("Trace: "))
    {
      return;
    }

    std::lock_guard lk(s_lock);
    if (s_frozen || !s_full)
      return;

    std::string line;
    line.reserve(type.size() + text.size() + 16);
    if (!type.empty())
    {
      line.append(type);
      line.append(": ");
    }
    line.append(text.substr(0, MAX_LOG_LINE));
    if (line == s_last_log_line)
    {
      ++s_log_repeats;
      return;
    }
    FlushRepeatsLocked();
    s_last_log_line = line;

    const char* color = "\x1b[0m";
    if (level == Common::Log::LogLevel::LERROR)
      color = "\x1b[31m";
    else if (level == Common::Log::LogLevel::LWARNING)
      color = "\x1b[33m";
    Write(s_full, std::string(color) + line + "\x1b[0m\n");
  }
};
}  // namespace

void Initialize(PrintConsole* console)
{
  std::lock_guard lk(s_lock);
  s_full = console;
}

void InstallLogListener()
{
  auto* log_manager = Common::Log::LogManager::GetInstance();
  log_manager->RegisterListener(Common::Log::LogListener::CONSOLE_LISTENER,
                                std::make_unique<ScreenLogListener>());
  log_manager->EnableListener(Common::Log::LogListener::CONSOLE_LISTENER, true);
}

void Print(const std::string& text)
{
  std::lock_guard lk(s_lock);
  if (s_frozen || !s_full)
    return;
  FlushRepeatsLocked();
  Write(s_full, text);
}

void SetHidden(bool hidden)
{
  std::lock_guard lk(s_lock);
  s_hidden = hidden;
}

void DrawWhileHidden(const std::function<void()>& draw)
{
  std::lock_guard lk(s_lock);
  if (s_hidden && !s_frozen)
    draw();
}

void ShowFinalScreen(const std::string& text)
{
  std::lock_guard lk(s_lock);
  if (s_frozen || !s_full)
    return;
  if (s_hidden)
  {
    consoleInit(GFX_BOTTOM, s_full);
    s_hidden = false;
  }
  consoleSelect(s_full);
  consoleClear();
  Write(s_full, text);
  s_frozen = true;
}
}  // namespace Dolphin3DS::BottomScreen
