// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Dolphin3DS: Dolphin for the New Nintendo 3DS (homebrew, devkitARM/libctru).
//
// Top screen: details of the highlighted game, then the emulated picture. Bottom screen: game list,
// settings and controls.

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <fmt/format.h>

#include "Common/CTR/CTRInclude.h"
#include "Common/CTR/CTRMemory.h"
#include "Common/CTR/Cores.h"
#include "Common/CTR/CpuProfile.h"
#include "Common/CTR/InputDebug.h"
#include "Common/CommonPaths.h"
#include "Common/CommonTypes.h"
#include "Common/Config/Config.h"
#include "Common/Hash.h"
#include "Common/Logging/Log.h"
#include "Common/StringUtil.h"
#include "Common/WindowSystemInfo.h"
#include "Core/Boot/Boot.h"
#include "Core/BootManager.h"
#include "Core/Config/MainSettings.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/HW/SystemTimers.h"
#include "Core/PowerPC/CPUCoreBase.h"
#include "Core/PowerPC/JitArm11/JitArm11.h"
#include "Core/PowerPC/JitInterface.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/System.h"
#include "UICommon/UICommon.h"
#include "VideoBackends/Software/CTRGPU.h"
#include "VideoCommon/CommandProcessor.h"
#include "VideoCommon/FrameSkip.h"

#include "Dolphin3DS/BottomScreen.h"
#include "Dolphin3DS/CpuBenchmark.h"
#include "Dolphin3DS/Fatal.h"
#include "Dolphin3DS/Frontend.h"
#include "Dolphin3DS/GameList.h"
#include "Dolphin3DS/MemoryMode.h"
#include "Dolphin3DS/MenuView.h"
#include "Dolphin3DS/Present.h"
#include "Dolphin3DS/Settings.h"
#include "Dolphin3DS/Storage.h"
#include "Dolphin3DS/ThreadHooks.h"
#include "Dolphin3DS/TopView.h"
#include "Dolphin3DS/TraceReport.h"

// The heap and linear heap sizes are managed by HeapCTR.cpp.

// libctru carves the main thread's stack out of the heap; its 32 KiB default is far too small for
// Dolphin's config loading and boot path, which run on this thread.
extern "C" ctru_u32 __stacksize__;
extern "C" ctru_u32 __ctru_heap_size;  // libctru; HeapCTR.cpp keeps it up to date.
// HeapCensus.cpp
extern "C" size_t Dolphin3DS_HeapInUseBytes(void);
extern "C" size_t Dolphin3DS_HeapCensus(char* out, size_t out_size, int max_entries,
                                        int max_callers);
ctru_u32 __stacksize__ = 1024 * 1024;

namespace CpuProfile = Common::CTR::CpuProfile;

namespace
{
PrintConsole s_top_console;
PrintConsole s_bottom_console;

std::atomic<bool> s_stop_requested{false};
std::atomic<bool> s_menu_open{false};
std::mutex s_status_lock;
std::string s_status_line;

constexpr const char* VERSION_STRING = "Dolphin3DS (Dolphin port for New 3DS)";

// A checksum of the program's code, which tells in dolphin.log which build wrote it.
u32 GetCodeChecksum()
{
  MemInfo code;
  PageInfo page;
  if (R_FAILED(svcQueryMemory(&code, &page, reinterpret_cast<uintptr_t>(&GetCodeChecksum))))
    return 0;
  return Common::ComputeCRC32(reinterpret_cast<const u8*>(uintptr_t{code.base_addr}), code.size);
}

u32 WaitForKeys(u32 mask)
{
  while (aptMainLoop())
  {
    hidScanInput();
    const u32 down = hidKeysDown();
    if (down & mask)
      return down;
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }
  return 0;
}

// Returns true if the user chose to exit.
bool CheckMemoryMode(const Dolphin3DS::MemoryMode::MemoryInfo& memory)
{
  if (Dolphin3DS::MemoryMode::HasExtendedMemory(memory))
    return false;

  consoleSelect(&s_top_console);
  std::printf(
      "\n\x1b[33mDolphin3DS needs a New 3DS.\x1b[0m\nIts CIA asks for the 178 MB mode, but\n"
      "this console gave it %lu MiB.\n\n B: continue anyway (will likely fail)\n"
      " START: exit\n",
      static_cast<unsigned long>(memory.app_region_size >> 20));
  return !(WaitForKeys(KEY_B | KEY_START) & KEY_B);
}

void PrintStatus(const char* fmt, const std::string& arg = {})
{
  consoleSelect(&s_bottom_console);
  std::printf(fmt, arg.c_str());
}

// Mounts the RomFS that carries Dolphin's Sys files, then tidies an SD card set up by an earlier
// build (unpacked Sys/, data in User/).
void PrepareStorage()
{
  Dolphin3DS::Storage::MountBundledFiles();

  bool printed = false;
  Dolphin3DS::Storage::MigrateOldLayout([&printed](const std::string& line) {
    consoleSelect(&s_bottom_console);
    std::printf("%s\n", line.c_str());
    gfxFlushBuffers();
    gfxSwapBuffers();
    printed = true;
  });
  if (printed)
    std::printf("\n");
}

// Follows a button press from the 3DS to the game in dolphin.log: every change of the link and the
// gate, and a held button every few seconds. Counters are per second.
void LogInput(bool is_wii, double seconds, std::array<u32, 3>* last_counts)
{
  namespace InputDebug = Common::CTR::InputDebug;
  const u32 reads = InputDebug::s_device_reads.load(std::memory_order_relaxed);
  const u32 gc_polls = InputDebug::s_gc_polls.load(std::memory_order_relaxed);
  const u32 wii_updates = InputDebug::s_wii_updates.load(std::memory_order_relaxed);
  const auto rate = [seconds](u32 now, u32 before) {
    return unsigned(double(now - before) / seconds + 0.5);
  };
  const unsigned reads_rate = rate(reads, (*last_counts)[0]);
  const unsigned game_rate =
      is_wii ? rate(wii_updates, (*last_counts)[2]) : rate(gc_polls, (*last_counts)[1]);
  *last_counts = {reads, gc_polls, wii_updates};

  const u32 keys = InputDebug::s_keys_held.load(std::memory_order_relaxed) & 0xFFFFF;
  const int gate = InputDebug::s_gate.load(std::memory_order_relaxed);
  const int link = is_wii ? InputDebug::s_wii_link.load(std::memory_order_relaxed) :
                            InputDebug::s_gc_connected.load(std::memory_order_relaxed);
  const u32 game_buttons = is_wii ? InputDebug::s_wii_buttons.load(std::memory_order_relaxed) :
                                    InputDebug::s_gc_buttons.load(std::memory_order_relaxed);

  static int s_logged_state = -100;
  static u64 s_last_press_log = 0;
  const int state = link * 4 + (gate + 1);
  const u64 now = osGetTime();
  if (state != s_logged_state || (keys != 0 && now - s_last_press_log >= 3000))
  {
    NOTICE_LOG_FMT(CONTROLLERINTERFACE,
                   "Input: 3DS keys {:05X} ({}/s), gate {}, {} {}, game buttons {:04X} ({}/s)",
                   keys, reads_rate, gate, is_wii ? "Wii Remote link" : "GC pad connected", link,
                   game_buttons, game_rate);
    s_logged_state = state;
    if (keys != 0)
      s_last_press_log = now;
  }
}

// The panel's last six lines: where the time goes, and how much there is to do. The same goes into
// dolphin.log from time to time.
class LoadPanel
{
public:
  // How far the game has got, by this console's clock.
  struct Progress
  {
    double seconds;       // by the clock
    double game_seconds;  // by the game's own clock
    u32 frames;           // drawn
  };

  explicit LoadPanel(const Progress& progress) : m_last(Read(progress)), m_last_logged(m_last) {}

  // Call once per panel update.
  void Update(const Progress& progress)
  {
    namespace Screen = Dolphin3DS::BottomScreen;
    using FrameSkip::Phase;
    const Interval interval{m_last, Read(progress)};

    char line[64];
    std::snprintf(line, sizeof(line), "Cmd %.0f St %.0f Vtx %.0f Tex %.0f Copy %.0f GPU %.0f %%",
                  interval.VideoShare(Phase::Commands), interval.VideoShare(Phase::State),
                  interval.VideoShare(Phase::Vertices), interval.VideoShare(Phase::Textures),
                  interval.VideoShare(Phase::Copies), interval.VideoShare(Phase::GpuWait));
    Screen::SetPanelLine(4, line, "\x1b[90m");
    std::snprintf(line, sizeof(line), "Video %.0f%% Drawn %.0f%% Waits %.0f%% JIT %.0f%%",
                  interval.Share(&Counters::video_us), interval.DrawnShare(),
                  interval.Share(&Counters::cpu_wait_us), interval.Share(&Counters::jit_us));
    Screen::SetPanelLine(5, line, "\x1b[90m");

    ShowCpuTime(interval);
    ShowCpuEvents();

    std::snprintf(line, sizeof(line), "Frame %.0f draws>%.0f %.1fk tris %.0f tex",
                  interval.PerFrame(&Counters::draws), interval.PerFrame(&Counters::batches),
                  interval.PerFrame(&Counters::vertices) / 3000.0,
                  interval.PerFrame(&Counters::textures));
    Screen::SetPanelLine(8, line, "\x1b[90m");
    std::snprintf(line, sizeof(line), "%.0fk cmds/s %.0f waits/s",
                  interval.PerSecond(&Counters::commands) / 1000.0, interval.WaitsPerSecond());
    Screen::SetPanelLine(9, line, "\x1b[90m");
    m_last = interval.now;
  }

  // Writes the averages since the last time into dolphin.log.
  void Log(const Progress& progress)
  {
    using FrameSkip::Phase;
    const Interval interval{m_last_logged, Read(progress)};
    const auto& fifo = Core::System::GetInstance().GetCommandProcessor().GetFifo();
    NOTICE_LOG_FMT(
        VIDEO,
        "Profile: {:.2f}% speed for {:.0f} s, {:.2f} of {:.2f} frames/s drawn\n  Video {:.1f}%: "
        "commands {:.1f}% state {:.1f}% vertices {:.1f}% textures {:.1f}% copies {:.1f}% 3DS GPU "
        "{:.1f}%\n  Each frame: {:.0f} draws in {:.0f} batches, {:.1f}k triangles, {:.1f} "
        "textures\n"
        "  {:.0f}k commands/s, FIFO {} KiB, {:.0f} KiB/s in {:.0f} pieces/s\n"
        "  The CPU waited {:.1f}% of the time:{}\n  Video core events {}",
        interval.Speed(), interval.Seconds(), interval.PerSecond(&Counters::frames_drawn),
        interval.PerSecond(&Counters::frames_drawn) + interval.PerSecond(&Counters::frames_skipped),
        interval.Share(&Counters::video_us), interval.VideoShare(Phase::Commands),
        interval.VideoShare(Phase::State), interval.VideoShare(Phase::Vertices),
        interval.VideoShare(Phase::Textures), interval.VideoShare(Phase::Copies),
        interval.VideoShare(Phase::GpuWait), interval.PerFrame(&Counters::draws),
        interval.PerFrame(&Counters::batches), interval.PerFrame(&Counters::vertices) / 3000.0,
        interval.PerFrame(&Counters::textures), interval.PerSecond(&Counters::commands) / 1000.0,
        (fifo.CPEnd.load(std::memory_order_relaxed) -
         fifo.CPBase.load(std::memory_order_relaxed)) >>
            10,
        interval.PerSecond(&Counters::fifo_bytes) / 1024.0,
        interval.PerSecond(&Counters::fifo_pieces), interval.Share(&Counters::cpu_wait_us),
        interval.DescribeWaits(), CpuProfile::DescribeEvents(CpuProfile::Core::Video));
    m_last_logged = interval.now;
  }

private:
  struct Counters
  {
    Progress progress;

    // Microseconds of the video thread working, of the emulated CPU waiting for it, and of the JIT
    // compiling.
    u64 video_us;
    u64 cpu_wait_us;
    u64 jit_us;

    u32 draws;
    u32 batches;
    u32 vertices;
    u32 textures;
    u32 fifo_bytes;
    u32 fifo_pieces;
    u32 commands;
    u32 frames_drawn;
    u32 frames_skipped;

    // How often the emulated CPU waited for each FrameSkip::CpuWait, and for how many microseconds.
    std::array<u32, FrameSkip::NUM_CPU_WAITS> waits;
    std::array<u32, FrameSkip::NUM_CPU_WAITS> wait_times;

    // How often the two threads were found doing what.
    std::array<u32, CpuProfile::NUM_ACTIVITIES> cpu_samples;
    std::array<u32, CpuProfile::MAX_VIDEO_PHASES> video_samples;
  };

  static Counters Read(const Progress& progress)
  {
    constexpr auto get = [](const auto& counter) {
      return counter.load(std::memory_order_relaxed);
    };
    std::array<u32, FrameSkip::NUM_CPU_WAITS> waits;
    std::array<u32, FrameSkip::NUM_CPU_WAITS> wait_times;
    for (size_t i = 0; i < waits.size(); ++i)
    {
      waits[i] = get(FrameSkip::s_cpu_waits[i].count);
      wait_times[i] = get(FrameSkip::s_cpu_waits[i].time_us);
    }
    return {.progress = progress,
            .video_us = get(FrameSkip::s_gpu_busy_us),
            .cpu_wait_us = get(FrameSkip::s_cpu_wait_us),
            .jit_us = JitArm11::GetCompileTime(),
            .draws = get(FrameSkip::s_draws),
            .batches = get(FrameSkip::s_batches),
            .vertices = get(FrameSkip::s_vertices),
            .textures = get(FrameSkip::s_textures_converted),
            .fifo_bytes = get(FrameSkip::s_fifo_bytes),
            .fifo_pieces = get(FrameSkip::s_fifo_pieces),
            .commands = get(FrameSkip::s_commands),
            .frames_drawn = get(FrameSkip::s_frames_drawn),
            .frames_skipped = get(FrameSkip::s_frames_skipped),
            .waits = waits,
            .wait_times = wait_times,
            .cpu_samples = CpuProfile::GetSamples(),
            .video_samples = CpuProfile::GetVideoSamples()};
  }

  // The time between two readings. Shares are in percent of it.
  struct Interval
  {
    double Seconds() const { return now.progress.seconds - before.progress.seconds; }
    double Speed() const
    {
      return (now.progress.game_seconds - before.progress.game_seconds) / Seconds() * 100.0;
    }
    double Share(u64 Counters::*time) const
    {
      return double(now.*time - before.*time) / (Seconds() * 1'000'000.0) * 100.0;
    }
    double PerSecond(u32 Counters::*counter) const
    {
      return double(now.*counter - before.*counter) / Seconds();
    }
    double PerFrame(u32 Counters::*counter) const
    {
      return double(now.*counter - before.*counter) /
             std::max(now.progress.frames - before.progress.frames, 1u);
    }
    // How many of the frames were drawn.
    double DrawnShare() const
    {
      const u32 drawn = now.frames_drawn - before.frames_drawn;
      const u32 skipped = now.frames_skipped - before.frames_skipped;
      return drawn * 100.0 / std::max(drawn + skipped, 1u);
    }
    double WaitsPerSecond() const
    {
      u32 waits = 0;
      for (size_t i = 0; i < now.waits.size(); ++i)
        waits += now.waits[i] - before.waits[i];
      return waits / Seconds();
    }
    std::string DescribeWaits() const
    {
      std::string text;
      for (size_t i = 0; i < now.waits.size(); ++i)
      {
        const u32 count = now.waits[i] - before.waits[i];
        if (count == 0)
          continue;
        fmt::format_to(std::back_inserter(text), " {} {:.1f}% ({:.1f}/s)",
                       Dolphin3DS::TraceReport::GetName(static_cast<FrameSkip::CpuWait>(i)),
                       (now.wait_times[i] - before.wait_times[i]) / (Seconds() * 10'000.0),
                       count / Seconds());
      }
      return text;
    }
    double CpuShare(CpuProfile::Activity activity) const
    {
      return SampleShare(now.cpu_samples, before.cpu_samples, static_cast<size_t>(activity));
    }
    double VideoShare(FrameSkip::Phase phase) const
    {
      return SampleShare(now.video_samples, before.video_samples, static_cast<size_t>(phase));
    }

    template <size_t N>
    static double SampleShare(const std::array<u32, N>& now, const std::array<u32, N>& before,
                              size_t index)
    {
      u32 total = 0;
      for (size_t i = 0; i < N; ++i)
        total += now[i] - before[i];
      return double(now[index] - before[index]) * 100.0 / std::max(total, 1u);
    }

    const Counters& before;
    const Counters now;
  };

  // What the emulated CPU's thread did, apart from waiting for video and compiling.
  static void ShowCpuTime(const Interval& interval)
  {
    using CpuProfile::Activity;
    const auto share = [&](Activity activity) { return interval.CpuShare(activity); };
    char line[64];
    std::snprintf(line, sizeof(line), "Game %.0f HW %.0f Regs %.0f FIFO %.0f Snd %.0f Int %.0f %%",
                  share(Activity::Game), share(Activity::Events), share(Activity::Memory),
                  share(Activity::Fifo), share(Activity::Audio), share(Activity::Interpreter));
    Dolphin3DS::BottomScreen::SetPanelLine(6, line, "\x1b[90m");
  }

  // What slows the emulated CPU's core down, for each 1000 of its cycles: how many instructions it
  // got done, how many cycles it had to wait for instructions and for data, and cache misses.
  static void ShowCpuEvents()
  {
    using CpuProfile::Event;
    const auto rates = CpuProfile::GetEventRates(CpuProfile::Core::EmulatedCpu);
    const auto rate = [&rates](Event event) { return double(rates[size_t(event)]) * 1000.0; };
    if (rate(Event::Instructions) < 0.0)
      return;
    char line[64];
    std::snprintf(line, sizeof(line), "Core: %.0f done %.0f code %.0f data I%.0f D%.0f",
                  rate(Event::Instructions), rate(Event::WaitingForInstructions),
                  rate(Event::WaitingForData), rate(Event::InstructionCacheMisses),
                  rate(Event::DataReadMisses) + rate(Event::DataWriteMisses));
    Dolphin3DS::BottomScreen::SetPanelLine(7, line, "\x1b[90m");
  }

  Counters m_last;
  Counters m_last_logged;
};

// Where the memory went, in dolphin.log, each time Dolphin's own use has grown by a good bit: the
// heap, the big blocks (emulated RAM, ARAM, FIFO), and which allocations fill the heap.
void LogMemoryUse(size_t* logged_heap_use)
{
  constexpr size_t STEP = 4 * 1024 * 1024;
  const size_t heap_use = Dolphin3DS_HeapInUseBytes();
  if (heap_use < *logged_heap_use + STEP)
    return;
  *logged_heap_use = heap_use;

  static char census[4096];
  Dolphin3DS_HeapCensus(census, sizeof(census), 24, 6);
  NOTICE_LOG_FMT(COMMON,
                 "Memory: {} KiB free, heap {} KiB, big blocks {} KiB, linear {} KiB free\n{}",
                 osGetMemRegionFree(MEMREGION_APPLICATION) >> 10, __ctru_heap_size >> 10,
                 Common::CTR::GetLargeBlockTotal() >> 10, linearSpaceFree() >> 10, census);
}

void RunGame(const Dolphin3DS::GameList::Entry& entry, const WindowSystemInfo& wsi)
{
  namespace Screen = Dolphin3DS::BottomScreen;
  auto& system = Core::System::GetInstance();

  consoleSelect(&s_bottom_console);
  consoleClear();
  std::printf("Booting %s\n%s\n\n", entry.title.c_str(), entry.path.c_str());

  std::unique_ptr<BootParameters> boot = BootParameters::GenerateFromFile(entry.path);
  if (!boot)
  {
    std::printf("\x1b[31mCould not read this file.\x1b[0m\nPress B.\n");
    WaitForKeys(KEY_B);
    return;
  }

  // A .dol or .elf file says itself which console it's for.
  bool wii_clock = entry.platform == "Wii";
  if (const auto* executable = std::get_if<BootParameters::Executable>(&boot->parameters))
    wii_clock = executable->reader->IsWii();
  Dolphin3DS::Settings::ApplyCPUClock(wii_clock);

  // Bottom screen while the game runs: a fixed panel (game, speed, memory), and Dolphin's
  // warnings and errors scrolling underneath it.
  const bool is_wii = entry.platform == "Wii";
  Screen::EnterGameLayout();
  Screen::SetPanelLine(0, entry.title, "\x1b[36m");
  Screen::SetPanelLine(1, std::string(is_wii ? "Wii" : "GameCube") + "   SELECT: stop");
  Screen::SetPanelLine(2, "Starting...");
  Screen::Print("Hold buttons a bit longer than usual:\nthe slower the game runs, the less\n"
                "often it reads them.\n\n");
  if (is_wii)
  {
    Screen::Print("Wii Remote: touch screen = pointer,\nX/Y = 1/2, ZL/ZR = -/HOME, START = +,\n"
                  "C-Stick = shake, Circle Pad/L/R =\nNunchuk stick/Z/C.\n\n");
  }
  else
  {
    Screen::Print("GameCube pad: same buttons, ZL/ZR = Z.\n\n");
  }

  NOTICE_LOG_FMT(
      COMMON,
      "Dolphin3DS, code {:08x}: video on core {}, sound, disc reads and the like on core "
      "{}",
      GetCodeChecksum(), std::max(Common::CTR::GetVideoCore(), 0),
      std::max(Common::CTR::GetHelperCore(), 0));
  Dolphin3DS::LogCpuSpeed();

  Dolphin3DS::Present::EnterEmulationMode();
  s_stop_requested = false;
  Dolphin3DS::Settings::ApplyFrameskip();
  Dolphin3DS::Settings::ApplyScreenSize();

  if (!BootManager::BootCore(system, std::move(boot), wsi))
  {
    Screen::Print("\x1b[31mBoot failed.\x1b[0m\nPress B.\n");
    WaitForKeys(KEY_B);
    Dolphin3DS::Present::LeaveEmulationMode();
    Screen::LeaveGameLayout();
    return;
  }

  // The game's own settings have been loaded by now.
  if (const int clock = Dolphin3DS::Settings::ActiveCPUClock(); clock != 100)
  {
    const std::string suffix = "  CPU " + std::to_string(clock) + "%";
    Screen::SetPanelLine(
        0, entry.title.substr(0, Dolphin3DS::BottomScreen::COLUMNS - suffix.size()) + suffix,
        "\x1b[36m");
  }
  NOTICE_LOG_FMT(COMMON, "Dolphin3DS: virtual CPU clock {}%",
                 Dolphin3DS::Settings::ActiveCPUClock());

  // Speed is measured from emulated CPU time here rather than from Dolphin's own speed meter,
  // which needs two samples within one second and so goes blank below ~0.1% speed.
  constexpr u64 PANEL_INTERVAL_MS = 1000;
  // Reports of the speed and of what takes the time, in dolphin.log.
  constexpr u64 PROFILE_INTERVAL_MS = 60'000;
  static_assert(FrameSkip::NUM_PHASES <= CpuProfile::MAX_VIDEO_PHASES);
  CpuProfile::Start(&FrameSkip::s_phase);
  const auto get_progress = [&system]() -> LoadPanel::Progress {
    return {.seconds = double(osGetTime()) / 1000.0,
            .game_seconds = double(system.GetCoreTiming().GetTicks()) /
                            double(system.GetSystemTimers().GetTicksPerSecond()),
            .frames = Dolphin3DS::Present::GetFrameCount()};
  };
  u64 last_profile = osGetTime();
  u64 last_tick = osGetTime();
  LoadPanel::Progress last_progress = get_progress();
  LoadPanel load_panel(last_progress);
  size_t logged_heap_use = 0;
  bool first_sample = true;
  std::array<u32, 3> last_input_counts{
      Common::CTR::InputDebug::s_device_reads.load(std::memory_order_relaxed),
      Common::CTR::InputDebug::s_gc_polls.load(std::memory_order_relaxed),
      Common::CTR::InputDebug::s_wii_updates.load(std::memory_order_relaxed)};
  while (aptMainLoop())
  {
    if (Dolphin3DS::Fatal::InProgress())
    {
      svcSleepThread(50'000'000LL);
      continue;
    }
    hidScanInput();
    if (hidKeysDown() & KEY_SELECT)
      s_stop_requested = true;
    if (s_stop_requested)
      break;

    Core::HostDispatchJobs(system);
    if (Core::IsUninitialized(system))
      break;

    Dolphin3DS::Present::PresentPendingFrame();

    const u64 now = osGetTime();
    if (now - last_tick >= PANEL_INTERVAL_MS)
    {
      const LoadPanel::Progress progress = get_progress();
      const double seconds = std::max(progress.seconds - last_progress.seconds, 0.001);
      const double game_seconds = progress.game_seconds;
      const double speed = (game_seconds - last_progress.game_seconds) / seconds * 100.0;
      char line[64];
      if (first_sample)
      {
        std::snprintf(line, sizeof(line), "Speed --   Game time %u:%04.1f",
                      unsigned(game_seconds / 60), std::fmod(game_seconds, 60.0));
      }
      else
      {
        std::snprintf(line, sizeof(line), "Speed %.2f%%   Game time %u:%04.1f", speed,
                      unsigned(game_seconds / 60), std::fmod(game_seconds, 60.0));
      }
      Screen::SetPanelLine(2, line);

      const char* cpu = "interp";
      if (system.GetPowerPC().GetMode() == PowerPC::CoreMode::JIT)
      {
        const CPUCoreBase* core = system.GetJitInterface().GetCore();
        cpu = core && std::string_view(core->GetName()) == "JitArm11" ? "JIT" : "cached";
      }
      const char* video = "SW";
      if (SW::CTRGPU::IsRunning())
        video = SW::CTRGPU::IsDrawingVertices() ? "GPU" : "compat";
      Screen::SetPanelLine(1, std::string(is_wii ? "Wii" : "GC") + "  CPU " + cpu + "  Video " +
                                  video + "  SELECT stop");

      std::snprintf(line, sizeof(line), "Frames %lu (%.2f/s) Free %lu Heap %lu MB",
                    static_cast<unsigned long>(progress.frames),
                    double(progress.frames - last_progress.frames) / seconds,
                    static_cast<unsigned long>(osGetMemRegionFree(MEMREGION_APPLICATION) >> 20),
                    static_cast<unsigned long>(__ctru_heap_size >> 20));
      Screen::SetPanelLine(3, line);
      LogMemoryUse(&logged_heap_use);

      if (!first_sample)
      {
        load_panel.Update(progress);
      }
      else
      {
        std::string status;
        {
          std::lock_guard lk(s_status_lock);
          status = s_status_line;
        }
        Screen::SetPanelLine(4, status);
      }
      LogInput(is_wii, seconds, &last_input_counts);

      first_sample = false;
      last_progress = progress;
      last_tick = now;
    }
    if (now - last_profile >= PROFILE_INTERVAL_MS)
    {
      constexpr size_t TRACE_ENTRIES = 200;
      const auto trace = Dolphin3DS::TraceReport::Take(TRACE_ENTRIES);
      JitArm11::RequestProfile();
      load_panel.Log(get_progress());
      Dolphin3DS::TraceReport::Log(trace);
      last_profile = now;
    }
    gspWaitForVBlank();
  }

  Screen::SetPanelLine(2, "Stopping...");
  if (s_stop_requested && !Core::IsUninitialized(system))
  {
    // For the log: what has taken the time since the last report, what happened in the last frames,
    // and what the picture on the screen is made of. The game has to draw one more for that, if it
    // can.
    constexpr u64 MAX_REPORT_TIME_MS = 3000;
    constexpr size_t TRACE_ENTRIES = 700;
    const auto trace = Dolphin3DS::TraceReport::Take(TRACE_ENTRIES);
    JitArm11::RequestProfile();
    load_panel.Log(get_progress());
    Dolphin3DS::TraceReport::Log(trace);
    SW::CTRGPU::RequestReport();
    const u64 start = osGetTime();
    while (SW::CTRGPU::IsReportPending() && osGetTime() - start < MAX_REPORT_TIME_MS)
    {
      Core::HostDispatchJobs(system);
      gspWaitForVBlank();
    }
  }
  Core::Stop(system);
  Core::Shutdown(system);
  CpuProfile::Stop();
  FrameSkip::s_max_skip = 0;
  FrameSkip::s_fixed_skip = 0;
  Dolphin3DS::Present::LeaveEmulationMode();
  Screen::LeaveGameLayout();
}

// The menu draws into the bottom screen's framebuffer in place of the text console.
void OpenMenu(Dolphin3DS::MenuView* menu)
{
  Dolphin3DS::BottomScreen::SetHidden(true);
  gfxSetScreenFormat(GFX_BOTTOM, GSP_BGR8_OES);
  gfxSetDoubleBuffering(GFX_BOTTOM, false);
  menu->Resume();
}

// While the menu is up, the top screen shows the highlighted game instead of the text console.
void OpenTopScreen(Dolphin3DS::TopView* top)
{
  gfxSetScreenFormat(GFX_TOP, GSP_BGR8_OES);
  gfxSetDoubleBuffering(GFX_TOP, false);
  top->Invalidate();
}

void CloseMenu()
{
  consoleInit(GFX_BOTTOM, &s_bottom_console);
  Dolphin3DS::BottomScreen::SetHidden(false);
}

// A framebuffer is stored a column at a time, bottom row first, blue first.
void CopyToScreen(gfxScreen_t screen, const std::vector<std::uint32_t>& pixels, int width,
                  int height)
{
  u8* fb = gfxGetFramebuffer(screen, GFX_LEFT, nullptr, nullptr);
  for (int x = 0; x < width; ++x)
  {
    u8* out = fb + size_t(x) * height * 3;
    for (int y = height - 1; y >= 0; --y)
    {
      const u32 color = pixels[y * width + x];
      *out++ = u8(color);
      *out++ = u8(color >> 8);
      *out++ = u8(color >> 16);
    }
  }
}

void DrawMenu(Dolphin3DS::MenuView* menu)
{
  CopyToScreen(GFX_BOTTOM, menu->Draw(consoleGetDefault()->font.gfx),
               Dolphin3DS::MenuView::WIDTH, Dolphin3DS::MenuView::HEIGHT);
}

// Keeps the top screen on the highlighted game. The box art is read from the SD card only once the
// cursor has rested on a game, so that scrolling through the list stays smooth.
class TopScreen
{
public:
  // After the list of games has changed.
  void Forget() { m_game = -1; }
  void Open() { OpenTopScreen(&m_view); }

  void Update(const std::vector<Dolphin3DS::GameList::Entry>& games, int cursor)
  {
    constexpr int ART_DELAY_FRAMES = 10;
    const int game = games.empty() ? -2 : cursor;
    if (game != m_game)
    {
      m_game = game;
      m_wait = ART_DELAY_FRAMES;
      if (game < 0)
      {
        m_view.SetGame({});
      }
      else
      {
        const auto& entry = games[game];
        m_view.SetGame({entry.title, entry.platform, entry.region, entry.game_id});
      }
    }
    else if (m_wait > 0 && --m_wait == 0 && game >= 0)
    {
      Dolphin3DS::GameList::Image art;
      if (Dolphin3DS::GameList::LoadArt(games[game], &art))
        m_view.SetArt(art.rgba.data(), art.width, art.height);
    }
    if (m_view.NeedsRedraw())
    {
      CopyToScreen(GFX_TOP, m_view.Draw(consoleGetDefault()->font.gfx),
                   Dolphin3DS::TopView::WIDTH, Dolphin3DS::TopView::HEIGHT);
    }
  }

private:
  Dolphin3DS::TopView m_view;
  int m_game = -1;  // the game shown; -1 = none yet, -2 = the list is empty
  int m_wait = 0;
};

Dolphin3DS::MenuView::Input ReadMenuInput()
{
  Dolphin3DS::MenuView::Input input;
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

// Asks for a CPU clock with the system's software keyboard. Returns nothing if the player cancels,
// and sets *failed if the keyboard didn't work.
std::optional<int> AskForCPUClock(bool wii, int current, bool* failed)
{
  SwkbdState keyboard;
  swkbdInit(&keyboard, SWKBD_TYPE_NUMPAD, 2, 3);
  char hint[64];
  std::snprintf(hint, sizeof(hint), "%s CPU clock %d-%d%%, now %d%%", wii ? "Wii" : "GC",
                Dolphin3DS::Settings::MIN_CPU_CLOCK, Dolphin3DS::Settings::MAX_CPU_CLOCK, current);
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

void LoadMenuSettings(Dolphin3DS::MenuView* menu)
{
  using Menu = Dolphin3DS::MenuView;
  menu->SetChoice(Menu::CPU_CORE, Dolphin3DS::Settings::GetCPUChoice());
  menu->SetChoice(Menu::RENDERER, Dolphin3DS::Settings::GetRendererChoice());
  menu->SetChoice(Menu::DUAL_CORE, Dolphin3DS::Settings::GetDualCoreChoice());
  menu->SetChoice(Menu::AUDIO, Dolphin3DS::Settings::GetAudio());
  menu->SetChoice(Menu::FRAMESKIP, Dolphin3DS::Settings::GetFrameskip());
  menu->SetChoice(Menu::SCREEN_SIZE, Dolphin3DS::Settings::GetStretched());
  menu->SetClock(0, Dolphin3DS::Settings::GetCPUClock(false));
  menu->SetClock(1, Dolphin3DS::Settings::GetCPUClock(true));
}

void SetMenuGames(Dolphin3DS::MenuView* menu, const std::vector<Dolphin3DS::GameList::Entry>& games)
{
  std::vector<Dolphin3DS::MenuView::Game> list;
  for (const auto& game : games)
    list.push_back({game.title, game.platform});
  menu->SetGames(std::move(list), Dolphin3DS::Settings::GamesDir());
}

}  // namespace

namespace Dolphin3DS::Frontend
{
bool IsMenuOpen()
{
  return s_menu_open.load();
}

void RequestStop()
{
  s_stop_requested = true;
}

void SetStatusLine(const std::string& line)
{
  std::lock_guard lk(s_status_lock);
  s_status_line = line;
}
}  // namespace Dolphin3DS::Frontend

int main()
{
  gfxInitDefault();
  consoleInit(GFX_TOP, &s_top_console);
  consoleInit(GFX_BOTTOM, &s_bottom_console);
  Dolphin3DS::Fatal::Install(&s_bottom_console);

  // New 3DS: 804 MHz and the L2 cache.
  osSetSpeedupEnable(true);

  const Dolphin3DS::MemoryMode::MemoryInfo memory = Dolphin3DS::MemoryMode::Query();
  consoleSelect(&s_top_console);
  std::printf("\x1b[36m%s\x1b[0m\n", VERSION_STRING);

  if (CheckMemoryMode(memory))
  {
    gfxExit();
    Dolphin3DS::Fatal::MarkCleanExit();
    return 0;
  }

  PrepareStorage();

  std::string error;
  if (!Dolphin3DS::Settings::EnsureDirectories(&error))
  {
    PrintStatus("\x1b[31m%s\x1b[0m\n\nPress START to exit.\n", error);
    WaitForKeys(KEY_START);
    gfxExit();
    Dolphin3DS::Fatal::MarkCleanExit();
    return 1;
  }

  Dolphin3DS::ThreadHooks::Initialize();

  PrintStatus("Starting Dolphin...\n");
  UICommon::SetUserDirectory(Dolphin3DS::Settings::UserDir());
  Dolphin3DS::Settings::ApplyUserLayout();
  Dolphin3DS::Settings::PrepareLogFile();
  UICommon::Init();
  Dolphin3DS::Settings::EnableLogFile();
  Dolphin3DS::BottomScreen::InstallLogListener();
  Dolphin3DS::Settings::ApplyFirstRunDefaults();

  WindowSystemInfo wsi;
  wsi.type = WindowSystemType::Headless;
  UICommon::InitControllers(wsi);
  Dolphin3DS::Present::Initialize();

  std::vector<Dolphin3DS::GameList::Entry> games =
      Dolphin3DS::GameList::Scan(Dolphin3DS::Settings::GamesDir());
  Dolphin3DS::MenuView menu;
  using Menu = Dolphin3DS::MenuView;
  SetMenuGames(&menu, games);
  LoadMenuSettings(&menu);
  OpenMenu(&menu);
  TopScreen top;
  top.Open();

  while (aptMainLoop())
  {
    if (Dolphin3DS::Fatal::InProgress())
    {
      svcSleepThread(50'000'000LL);
      continue;
    }
    hidScanInput();
    if (hidKeysDown() & KEY_START)
      break;

    switch (menu.Update(ReadMenuInput()))
    {
    case Dolphin3DS::MenuView::Action::Play:
      CloseMenu();
      RunGame(games[menu.Cursor()], wsi);
      OpenMenu(&menu);
      top.Open();
      DrawMenu(&menu);
      break;
    case Dolphin3DS::MenuView::Action::Rescan:
      games = Dolphin3DS::GameList::Scan(Dolphin3DS::Settings::GamesDir());
      SetMenuGames(&menu, games);
      top.Forget();
      break;
    case Dolphin3DS::MenuView::Action::ChangeSetting:
    {
      const int choice = menu.Choice(menu.EditedSetting());
      switch (menu.EditedSetting())
      {
      case Menu::CPU_CORE:
        Dolphin3DS::Settings::SetCPUChoice(choice);
        break;
      case Menu::RENDERER:
        Dolphin3DS::Settings::SetRendererChoice(choice);
        break;
      case Menu::DUAL_CORE:
        Dolphin3DS::Settings::SetDualCoreChoice(choice);
        break;
      case Menu::AUDIO:
        Dolphin3DS::Settings::SetAudio(choice != 0);
        break;
      case Menu::FRAMESKIP:
        Dolphin3DS::Settings::SetFrameskip(choice);
        break;
      case Menu::SCREEN_SIZE:
        Dolphin3DS::Settings::SetStretched(choice != 0);
        break;
      }
    }
      break;
    case Dolphin3DS::MenuView::Action::ResetDefaults:
      Dolphin3DS::Settings::ResetToDefaults();
      LoadMenuSettings(&menu);
      menu.SetNotice("Settings reset");
      break;
    case Dolphin3DS::MenuView::Action::ChangeClock:
      Dolphin3DS::Settings::SetCPUClock(menu.EditedClock() == 1, menu.Clock(menu.EditedClock()));
      break;
    case Dolphin3DS::MenuView::Action::TypeClock:
    {
      const int console = menu.EditedClock();
      bool failed = false;
      const auto value = AskForCPUClock(console == 1, menu.Clock(console), &failed);
      if (value)
      {
        menu.SetClock(console, *value);
        Dolphin3DS::Settings::SetCPUClock(console == 1, menu.Clock(console));
      }
      if (failed)
        menu.SetNotice("No keyboard: use Left/Right");
      // A button still held from the keyboard mustn't count as a new press.
      hidScanInput();
      OpenMenu(&menu);
      // The keyboard drew over both screens.
      top.Open();
      break;
    }
    case Dolphin3DS::MenuView::Action::None:
      break;
    }
    if (menu.NeedsRedraw())
      DrawMenu(&menu);
    top.Update(games, menu.Cursor());

    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
  }

  Dolphin3DS::Present::Shutdown();
  UICommon::ShutdownControllers();
  UICommon::Shutdown();
  Dolphin3DS::Storage::UnmountBundledFiles();
  gfxExit();
  Dolphin3DS::Fatal::MarkCleanExit();
  return 0;
}
