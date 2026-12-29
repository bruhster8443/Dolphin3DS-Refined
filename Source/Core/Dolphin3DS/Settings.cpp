// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Dolphin3DS/Settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

#include <fmt/format.h>

#include "Common/CommonPaths.h"
#include "Common/Config/Config.h"
#include "Common/Config/Layer.h"
#include "Common/FileUtil.h"
#include "Common/IniFile.h"
#include "Common/Logging/Log.h"

#include "Core/Config/GraphicsSettings.h"
#include "Core/Config/MainSettings.h"
#include "Core/HW/GCPad.h"
#include "Core/HW/Wiimote.h"
#include "Core/PowerPC/PowerPC.h"
#include "Dolphin3DS/Present.h"
#include "Dolphin3DS/Storage.h"
#include "InputCommon/InputConfig.h"
#include "VideoBackends/Software/CTRGPU.h"
#include "VideoCommon/FrameSkip.h"

namespace Dolphin3DS::Settings
{
namespace
{
// Dolphin3DS's own settings are in Dolphin.ini, like Dolphin's.
const Config::Info<int> DEFAULTS_VERSION{{Config::System::Main, "Dolphin3DS", "DefaultsVersion"},
                                         0};
const Config::Info<bool> SHOW_DETAILS{{Config::System::Main, "Dolphin3DS", "ShowDetails"}, false};
const Config::Info<int> GC_CPU_CLOCK{{Config::System::Main, "Dolphin3DS", "GCCPUClock"}, 100};
const Config::Info<int> WII_CPU_CLOCK{{Config::System::Main, "Dolphin3DS", "WiiCPUClock"}, 100};
const Config::Info<int> FRAMESKIP{{Config::System::Main, "Dolphin3DS", "Frameskip"},
                                  FRAMESKIP_AUTO};
const Config::Info<bool> STRETCHED{{Config::System::Main, "Dolphin3DS", "Stretched"}, false};
const Config::Info<bool> BOTTOM_SCREEN{{Config::System::Main, "Dolphin3DS", "BottomScreen"}, true};
}  // namespace

std::string CoversDir()
{
  return RootDir() + "Covers" DIR_SEP;
}

std::string RootDir()
{
  return DOLPHIN_3DS_ROOT_DIR DIR_SEP;
}

std::string UserDir()
{
  return RootDir();
}

std::string GamesDir()
{
  return RootDir() + "Games" DIR_SEP;
}

std::string ConfigDir()
{
  return RootDir() + CONFIG_DIR DIR_SEP;
}

std::string SavesDir()
{
  return RootDir() + "Saves" DIR_SEP;
}

std::string CacheDir()
{
  return RootDir() + CACHE_DIR DIR_SEP;
}

std::string LoadDir()
{
  return RootDir() + LOAD_DIR DIR_SEP;
}

void ApplyUserLayout()
{
  // UICommon::SetUserDirectory(UserDir()) already put Config/, Cache/ and Load/ in the root.
  // Dolphin's other folders are grouped, so that the root doesn't get crowded.
  const std::string saves = SavesDir();
  File::SetUserPath(D_GCUSER_IDX, saves + GC_USER_DIR);
  File::SetUserPath(D_WIIROOT_IDX, saves + WII_USER_DIR);
  File::SetUserPath(D_WIISYSCONF_IDX, saves + WII_USER_DIR DIR_SEP WII_SYSCONF_DIR);
  File::SetUserPath(F_WIISYSCONF_IDX,
                    saves + WII_USER_DIR DIR_SEP WII_SYSCONF_DIR DIR_SEP WII_SYSCONF);
  File::SetUserPath(D_STATESAVES_IDX, saves + "States");
  File::SetUserPath(D_TRIUSER_IDX, saves + TRI_USER_DIR);
  File::SetUserPath(D_WFSROOT_IDX, saves + WFSROOT_DIR);

  File::SetUserPath(D_GAMESETTINGS_IDX, ConfigDir() + GAMESETTINGS_DIR);

  // Folders that only appear when a debugging or capture feature is used.
  const std::string cache = CacheDir();
  File::SetUserPath(D_DUMP_IDX, cache + DUMP_DIR);
  File::SetUserPath(D_LOGS_IDX, cache + LOGS_DIR);
  File::SetUserPath(D_MAPS_IDX, cache + MAPS_DIR);
  File::SetUserPath(D_SCREENSHOTS_IDX, cache + SCREENSHOTS_DIR);
  File::SetUserPath(D_BACKUP_IDX, cache + BACKUP_DIR);
  File::SetUserPath(D_ASM_ROOT_IDX, cache + ASSEMBLY_DIR);
  File::SetUserPath(D_PIPES_IDX, cache + PIPES_DIR);
  File::SetUserPath(D_THEMES_IDX, cache + THEMES_DIR);
  File::SetUserPath(D_STYLES_IDX, cache + STYLES_DIR);

  // User-supplied content goes with the other mods.
  const std::string load = LoadDir();
  File::SetUserPath(D_SHADERS_IDX, load + SHADERS_DIR);
  File::SetUserPath(D_RESOURCEPACK_IDX, load + RESOURCEPACK_DIR);
}

bool EnsureDirectories(std::string* error)
{
  for (const std::string& dir : {GamesDir(), CoversDir(), ConfigDir(), SavesDir(), CacheDir()})
  {
    if (!File::CreateFullPath(dir) && !File::IsDirectory(dir))
    {
      *error = fmt::format("This folder couldn't be created on the SD card: {}",
                           Storage::GetVisiblePath(dir));
      return false;
    }
  }
  return true;
}

// The values are std::string on purpose: IniFile's Set() takes a string literal for a bool and
// writes "True".
using ControlMapping = std::initializer_list<std::pair<const char*, std::string>>;

static void WriteControllerProfile(const std::string& path, const std::string& section_name,
                                   const ControlMapping& mapping)
{
  Common::IniFile ini;
  Common::IniFile::Section* const section = ini.GetOrCreateSection(section_name);
  for (const auto& [key, value] : mapping)
    section->Set(key, value);
  if (!ini.Save(path))
    ERROR_LOG_FMT(COMMON, "Dolphin3DS: could not write {}", path);
}

// Maps the 3DS controls (InputCommon/ControllerInterface/CTR) to GameCube controller 1. SELECT is
// kept free for Dolphin3DS itself.
static void WriteDefaultGCPadProfile()
{
  WriteControllerProfile(File::GetUserPath(F_GCPADCONFIG_IDX), "GCPad1",
                         {
                             {"Device", "CTR/0/Nintendo 3DS"},
                             // Keep controller 1 plugged in even if the device is never found.
                             {"Options/Always Connected", "True"},
                             {"Buttons/A", "A"},
                             {"Buttons/B", "B"},
                             {"Buttons/X", "X"},
                             {"Buttons/Y", "Y"},
                             {"Buttons/Z", "ZR | ZL"},
                             {"Buttons/Start", "Start"},
                             {"Main Stick/Up", "`Circle Pad Up`"},
                             {"Main Stick/Down", "`Circle Pad Down`"},
                             {"Main Stick/Left", "`Circle Pad Left`"},
                             {"Main Stick/Right", "`Circle Pad Right`"},
                             {"C-Stick/Up", "`C-Stick Up`"},
                             {"C-Stick/Down", "`C-Stick Down`"},
                             {"C-Stick/Left", "`C-Stick Left`"},
                             {"C-Stick/Right", "`C-Stick Right`"},
                             {"Triggers/L", "L"},
                             {"Triggers/R", "R"},
                             {"Triggers/L-Analog", "L"},
                             {"Triggers/R-Analog", "R"},
                             {"D-Pad/Up", "`D-Pad Up`"},
                             {"D-Pad/Down", "`D-Pad Down`"},
                             {"D-Pad/Left", "`D-Pad Left`"},
                             {"D-Pad/Right", "`D-Pad Right`"},
                         });
}

// Emulated Wii Remote 1 with a Nunchuk. The touch screen is the pointer, the C-Stick (New 3DS nub)
// shakes the remote. SELECT is kept free for Dolphin3DS itself.
static void WriteDefaultWiimoteProfile()
{
  WriteControllerProfile(File::GetUserPath(F_WIIPADCONFIG_IDX), "Wiimote1",
                         {
                             {"Source", "1"},  // Emulated
                             {"Device", "CTR/0/Nintendo 3DS"},
                             {"Buttons/A", "A"},
                             {"Buttons/B", "B"},
                             {"Buttons/1", "X"},
                             {"Buttons/2", "Y"},
                             {"Buttons/-", "ZL"},
                             {"Buttons/+", "Start"},
                             {"Buttons/Home", "ZR"},
                             {"D-Pad/Up", "`D-Pad Up`"},
                             {"D-Pad/Down", "`D-Pad Down`"},
                             {"D-Pad/Left", "`D-Pad Left`"},
                             {"D-Pad/Right", "`D-Pad Right`"},
                             {"IR/Up", "`Touch Up`"},
                             {"IR/Down", "`Touch Down`"},
                             {"IR/Left", "`Touch Left`"},
                             {"IR/Right", "`Touch Right`"},
                             {"IR/Hide", "!Touch"},
                             {"Shake/X", "`C-Stick Up` | `C-Stick Down`"},
                             {"Shake/Y", "`C-Stick Left` | `C-Stick Right`"},
                             {"Shake/Z", "`C-Stick Up` | `C-Stick Down`"},
                             {"Extension", "Nunchuk"},
                             {"Nunchuk/Buttons/C", "R"},
                             {"Nunchuk/Buttons/Z", "L"},
                             {"Nunchuk/Stick/Up", "`Circle Pad Up`"},
                             {"Nunchuk/Stick/Down", "`Circle Pad Down`"},
                             {"Nunchuk/Stick/Left", "`Circle Pad Left`"},
                             {"Nunchuk/Stick/Right", "`Circle Pad Right`"},
                         });
}

// In case the files were deleted. (Dolphin has created them empty in the past, so a file alone
// doesn't mean anything.)
static void WriteMissingControls()
{
  // UICommon::Init() has read all files, so this doesn't need the SD card.
  const std::shared_ptr<Config::Layer> settings = Config::GetLayer(Config::LayerType::Base);
  if (!settings->Exists({Config::System::GCPad, "GCPad1", "Device"}))
    WriteDefaultGCPadProfile();
  if (!settings->Exists({Config::System::WiiPad, "Wiimote1", "Device"}))
    WriteDefaultWiimoteProfile();
}

static void SetDefaults()
{
  SetGameCode(GameCode::Jit);
  SetGraphics(Graphics::Gpu);
  SetTwoCores(TwoCores::Always);
  SetShowsDetails(false);

  // The emulated CPU runs on one core of the 3DS, and video on another one.
  Config::SetBase(Config::MAIN_CPU_THREAD, true);
  Config::SetBase(Config::MAIN_SYNC_GPU, false);
  Config::SetBase(Config::MAIN_SYNC_ON_SKIP_IDLE, true);
  Config::SetBase(Config::MAIN_CORRECT_TIME_DRIFT, false);
  Config::SetBase(Config::MAIN_JIT_FOLLOW_BRANCH, true);
  Config::SetBase(Config::MAIN_FASTMEM, false);
  Config::SetBase(Config::MAIN_FASTMEM_ARENA, false);
  Config::SetBase(Config::MAIN_LARGE_ENTRY_POINTS_MAP, false);
  // What hardly any game needs, but takes time.
  Config::SetBase(Config::MAIN_MMU, false);
  Config::SetBase(Config::MAIN_FPRF, false);
  Config::SetBase(Config::MAIN_ACCURATE_NANS, false);
  Config::SetBase(Config::MAIN_FLOAT_EXCEPTIONS, false);
  Config::SetBase(Config::MAIN_DIVIDE_BY_ZERO_EXCEPTIONS, false);
  Config::SetBase(Config::MAIN_ACCURATE_CPU_CACHE, false);
  Config::SetBase(Config::MAIN_ENABLE_CHEATS, false);

  Config::SetBase(Config::MAIN_SKIP_IPL, true);
  // Disc reads finish at once instead of at the speed of a real disc drive.
  Config::SetBase(Config::MAIN_FAST_DISC_SPEED, true);
  // No virtual SD card for Wii games: Dolphin would create a 128 MiB image on the 3DS's SD card.
  Config::SetBase(Config::MAIN_WII_SD_CARD, false);
  Config::SetBase(Config::MAIN_ANALYTICS_ENABLED, false);

  Config::SetBase(Config::MAIN_DSP_HLE, true);
  Config::SetBase(Config::MAIN_DSP_THREAD, false);
  Config::SetBase(Config::MAIN_AUDIO_BACKEND, std::string(BACKEND_NDSP));

  // (The 3DS GPU's renderer is a part of the software renderer.)
  Config::SetBase(Config::MAIN_GFX_BACKEND, std::string("Software Renderer"));
  Config::SetBase(Config::GFX_SHOW_FPS, false);
  Config::SetBase(Config::GFX_FAST_DEPTH_CALC, true);
  Config::SetBase(Config::GFX_DISABLE_FOG, true);
  Config::SetBase(Config::GFX_HACK_EFB_ACCESS_ENABLE, false);
  Config::SetBase(Config::GFX_HACK_EFB_DEFER_INVALIDATION, true);
  Config::SetBase(Config::GFX_HACK_BBOX_ENABLE, false);
  Config::SetBase(Config::GFX_HACK_SKIP_DUPLICATE_XFBS, true);
  Config::SetBase(Config::GFX_HACK_VERTEX_ROUNDING, false);
  Config::SetBase(Config::GFX_HACK_FAST_TEXTURE_SAMPLING, true);
  Config::SetBase(Config::GFX_ENHANCE_DISABLE_COPY_FILTER, true);
}

void ApplyDefaultsOnce()
{
  // Another one if existing settings have to change, too.
  constexpr int CURRENT_VERSION = 1;
  // These files said so in earlier builds: one for each time that defaults were added.
  constexpr const char* OLD_MARKERS[] = {"Dolphin3DS.defaults-v2", "Dolphin3DS.speed-v1",
                                         "Dolphin3DS.speed-v2", "Dolphin3DS.jit-v1",
                                         "Dolphin3DS.input-v3"};
  if (Config::Get(DEFAULTS_VERSION) == CURRENT_VERSION)
  {
    WriteMissingControls();
    return;
  }

  const bool has_settings = std::ranges::all_of(
      OLD_MARKERS, [](const char* name) { return File::Exists(ConfigDir() + name); });
  if (has_settings)
  {
    if (!Config::Get(Config::MAIN_JIT_CALLING_CONVENTION))  // the compatible JIT of old builds
      SetGameCode(GameCode::CompatibleJit);
    WriteMissingControls();
  }
  else
  {
    SetDefaults();
    WriteDefaultGCPadProfile();
    WriteDefaultWiimoteProfile();
  }
  Config::SetBase(Config::MAIN_JIT_CALLING_CONVENTION, true);
  Config::SetBase(DEFAULTS_VERSION, CURRENT_VERSION);
  Config::Save();
  NOTICE_LOG_FMT(COMMON, "Dolphin3DS: {} settings",
                 has_settings ? "Took over the" : "Wrote the default");
  for (const char* const name : OLD_MARKERS)
    File::Delete(ConfigDir() + name, File::IfAbsentBehavior::NoConsoleWarning);
}

void RestoreDefaults()
{
  SetDefaults();
  WriteDefaultGCPadProfile();
  WriteDefaultWiimoteProfile();
  Config::Save();
  Pad::LoadConfig();
  Wiimote::LoadConfig();
}

void Save()
{
  Config::Save();
}

GameCode GetGameCode()
{
  switch (Config::Get(Config::MAIN_CPU_CORE))
  {
  case PowerPC::CPUCore::CachedInterpreter:
    return GameCode::CachedInterpreter;
  case PowerPC::CPUCore::Interpreter:
    return GameCode::Interpreter;
  default:
    return Config::Get(Config::MAIN_JIT_COMPATIBLE) ? GameCode::CompatibleJit : GameCode::Jit;
  }
}

void SetGameCode(GameCode game_code)
{
  Config::SetBase(Config::MAIN_CPU_CORE,
                  game_code == GameCode::CachedInterpreter ? PowerPC::CPUCore::CachedInterpreter :
                  game_code == GameCode::Interpreter       ? PowerPC::CPUCore::Interpreter :
                                                             PowerPC::CPUCore::JITARM11);
  Config::SetBase(Config::MAIN_JIT_COMPATIBLE, game_code == GameCode::CompatibleJit);
}

Graphics GetGraphics()
{
  if (!Config::Get(Config::GFX_SW_USE_GPU))
    return Graphics::Software;
  return Config::Get(Config::GFX_SW_GPU_VERTICES) ? Graphics::Gpu : Graphics::CompatibleGpu;
}

void SetGraphics(Graphics graphics)
{
  Config::SetBase(Config::GFX_SW_USE_GPU, graphics != Graphics::Software);
  Config::SetBase(Config::GFX_SW_GPU_VERTICES, graphics == Graphics::Gpu);
  SW::CTRGPU::AllowGpuVertexTest();
}

TwoCores GetTwoCores()
{
  if (!Config::Get(Config::MAIN_ALWAYS_DUAL_CORE))
    return TwoCores::IfStable;
  return Config::Get(Config::MAIN_GAME_AHEAD_OF_VIDEO) ? TwoCores::Always : TwoCores::InStep;
}

void SetTwoCores(TwoCores two_cores)
{
  Config::SetBase(Config::MAIN_ALWAYS_DUAL_CORE, two_cores != TwoCores::IfStable);
  Config::SetBase(Config::MAIN_GAME_AHEAD_OF_VIDEO, two_cores == TwoCores::Always);
}

bool ShowsDetails()
{
  return Config::Get(SHOW_DETAILS);
}

void SetShowsDetails(bool shows_details)
{
  Config::SetBase(SHOW_DETAILS, shows_details);
}

bool GetAudio()
{
  return !Config::Get(Config::MAIN_AUDIO_MUTED);
}

void SetAudio(bool on)
{
  Config::SetBase(Config::MAIN_AUDIO_MUTED, !on);
}

int GetFrameskip()
{
  return std::clamp(Config::Get(FRAMESKIP), 0, FRAMESKIP_AUTO);
}

void SetFrameskip(int choice)
{
  Config::SetBase(FRAMESKIP, choice);
}

void ApplyFrameskip()
{
  const int choice = GetFrameskip();
  FrameSkip::s_max_skip = choice == FRAMESKIP_AUTO ? 3 : 0;
  FrameSkip::s_fixed_skip = choice == FRAMESKIP_AUTO ? 0 : choice;
}

bool GetStretched()
{
  return Config::Get(STRETCHED);
}

void SetStretched(bool stretched)
{
  Config::SetBase(STRETCHED, stretched);
}

void ApplyScreenSize()
{
  Present::SetStretched(GetStretched());
  SW::CTRGPU::SetStretched(GetStretched());
}

bool GetBottomScreen()
{
  return Config::Get(BOTTOM_SCREEN);
}

void SetBottomScreen(bool on)
{
  Config::SetBase(BOTTOM_SCREEN, on);
}

bool GetVISkip()
{
  return Config::Get(Config::GFX_HACK_VI_SKIP);
}

void SetVISkip(bool on)
{
  Config::SetBase(Config::GFX_HACK_VI_SKIP, on);
}

bool GetFastSquareRoot()
{
  return Config::Get(Config::MAIN_JIT_NATIVE_SQRT);
}

void SetFastSquareRoot(bool on)
{
  Config::SetBase(Config::MAIN_JIT_NATIVE_SQRT, on);
}

bool GetFastPhysics()
{
  return Config::Get(Config::MAIN_JIT_NATIVE_PHYSICS);
}

void SetFastPhysics(bool on)
{
  Config::SetBase(Config::MAIN_JIT_NATIVE_PHYSICS, on);
}

int GetCPUClock(bool wii)
{
  const int percent = Config::Get(wii ? WII_CPU_CLOCK : GC_CPU_CLOCK);
  return std::clamp(percent, MIN_CPU_CLOCK, MAX_CPU_CLOCK);
}

void SetCPUClock(bool wii, int percent)
{
  Config::SetBase(wii ? WII_CPU_CLOCK : GC_CPU_CLOCK,
                  std::clamp(percent, MIN_CPU_CLOCK, MAX_CPU_CLOCK));
}

void ApplyCPUClock(bool wii)
{
  const int percent = GetCPUClock(wii);
  if (percent == 100)
  {
    Config::DeleteKey(Config::LayerType::CurrentRun, Config::MAIN_OVERCLOCK_ENABLE);
    Config::DeleteKey(Config::LayerType::CurrentRun, Config::MAIN_OVERCLOCK);
    return;
  }
  // This goes over the game's own settings, and is never saved as Dolphin's setting.
  Config::SetCurrent(Config::MAIN_OVERCLOCK_ENABLE, true);
  Config::SetCurrent(Config::MAIN_OVERCLOCK, percent / 100.0f);
}

int ActiveCPUClock()
{
  if (!Config::Get(Config::MAIN_OVERCLOCK_ENABLE))
    return 100;
  return static_cast<int>(std::lround(Config::Get(Config::MAIN_OVERCLOCK) * 100.0f));
}

namespace
{
constexpr const char* PAD_EXPRESSIONS[NUM_PAD_CHOICES] = {"",  "A", "B",  "X",  "Y",
                                                          "L", "R", "ZL", "ZR", "ZR | ZL"};
constexpr const char* PAD_KEYS[] = {"Buttons/A",  "Buttons/B",  "Buttons/X", "Buttons/Y",
                                    "Triggers/L", "Triggers/R", "Buttons/Z"};
constexpr const char* DIRECTIONS[] = {"Up", "Down", "Left", "Right"};

// Through Dolphin's settings, so that saving them doesn't bring old controls back.
Config::Info<std::string> PadKey(const std::string& key)
{
  return {{Config::System::GCPad, "GCPad1", key}, ""};
}

// The Wii Remote's controls are in Dolphin.ini, as numbers: see RemoteInput and REMOTE_CHOICE_NAMES.
Config::Info<std::string> RemoteKey(int layout)
{
  return {{Config::System::Main, "Dolphin3DS", layout == 0 ? "RemoteUpright" : "RemoteSideways"},
          ""};
}

RemoteControls GetRemoteControls(int layout)
{
  RemoteControls controls;
  std::istringstream text(Config::Get(RemoteKey(layout)));
  for (int input = 0; input < NUM_REMOTE_INPUTS; ++input)
  {
    int& choice = controls[input];
    if (!(text >> choice) || choice < 0 || choice >= NumRemoteChoices(input))
      return DEFAULT_REMOTE_CONTROLS[layout];
  }
  return controls;
}

void SetRemoteControls(int layout, const RemoteControls& controls)
{
  std::string text;
  for (const int choice : controls)
    text += fmt::format("{}{}", text.empty() ? "" : " ", choice);
  Config::SetBase(RemoteKey(layout), text);
}

constexpr int REMOTE_START = 10;
constexpr int REMOTE_C_STICK = 11;
static_assert(NUM_PAD_CHOICES == REMOTE_START);
static_assert(std::size(REMOTE_CHOICE_NAMES) == NumRemoteChoices(REMOTE_SWING));
static_assert(std::size(REMOTE_DPAD_NAMES) == NumRemoteChoices(REMOTE_DPAD));

std::atomic<WiiController> s_wii_controller{WiiController::Nunchuk};

// Turns the Wii Remote with the Nunchuk of WiimoteNew.ini into one without it. What's not in here,
// such as the pointer, stays the same.
void FilterRemoteSettings(int index, Common::IniFile::Section* settings)
{
  const WiiController controller = s_wii_controller.load();
  if (index != 0 || controller == WiiController::Nunchuk)
    return;
  const bool is_sideways = controller == WiiController::Sideways;
  const RemoteControls controls = GetRemoteControls(is_sideways ? 1 : 0);

  const auto set = [settings](const std::string& key, const std::string& value) {
    settings->Set(key, value);
  };
  const auto get_button = [](int choice) -> std::string {
    if (choice < NUM_PAD_CHOICES)
      return PAD_EXPRESSIONS[choice];
    return choice == REMOTE_START ? "Start" : "";
  };
  set("Extension", "None");
  // Without an accessory, as some games don't start with one that they don't know.
  set("Extension/Attach MotionPlus", "False");
  set("Options/Upright Wiimote", "False");
  set("Options/Sideways Wiimote", is_sideways ? "True" : "False");

  constexpr std::pair<const char*, RemoteInput> BUTTONS[] = {
      {"A", REMOTE_A},         {"B", REMOTE_B},       {"1", REMOTE_ONE},    {"2", REMOTE_TWO},
      {"-", REMOTE_MINUS},     {"+", REMOTE_PLUS},    {"Home", REMOTE_HOME}};
  for (const auto& [name, input] : BUTTONS)
    set(std::string("Buttons/") + name, get_button(controls[input]));

  const auto get_shake = [&](RemoteInput input, const char* stick) {
    return controls[input] == REMOTE_C_STICK ? stick : get_button(controls[input]);
  };
  set("Shake/X", get_shake(REMOTE_SHAKE_SIDEWAYS, "`C-Stick Left` | `C-Stick Right`"));
  set("Shake/Y", "");
  set("Shake/Z", get_shake(REMOTE_SHAKE_UPRIGHT, "`C-Stick Up` | `C-Stick Down`"));

  // A stick swings it in its direction. With a button, it's always to the left.
  const int swing = controls[REMOTE_SWING];
  const int dpad = controls[REMOTE_DPAD];
  for (const std::string direction : DIRECTIONS)
  {
    const std::string circle_pad = "`Circle Pad " + direction + '`';
    const std::string dpad_button = "`D-Pad " + direction + '`';
    set("Swing/" + direction, swing == REMOTE_C_STICK  ? "`C-Stick " + direction + '`' :
                              swing > REMOTE_C_STICK   ? circle_pad :
                              direction == "Left"      ? get_button(swing) :
                                                         "");
    set("D-Pad/" + direction, dpad == 0 ? dpad_button :
                              dpad == 1 ? circle_pad :
                                          dpad_button + " | " + circle_pad);
  }
}

// The settings for each game are only written once they're changed.
Config::Info<int> WiiControllerKey(const std::string& game_id)
{
  return {{Config::System::Main, "Dolphin3DS", "WiiController" + game_id}, 0};
}

GCControls GetGCControls()
{
  GCControls controls;
  for (size_t i = 0; i < controls.buttons.size(); ++i)
  {
    const std::string expression = Config::Get(PadKey(PAD_KEYS[i]));
    controls.buttons[i] = -1;
    for (int choice = 0; choice < NUM_PAD_CHOICES; ++choice)
    {
      if (expression == PAD_EXPRESSIONS[choice])
        controls.buttons[i] = choice;
    }
  }
  controls.swapped = Config::Get(PadKey("D-Pad/Up")) == "`Circle Pad Up`";
  return controls;
}

void SetGCControls(const GCControls& controls)
{
  const GCControls old = GetGCControls();
  for (size_t i = 0; i < controls.buttons.size(); ++i)
  {
    const int choice = controls.buttons[i];
    if (choice < 0 || choice == old.buttons[i])
      continue;
    Config::SetBase(PadKey(PAD_KEYS[i]), std::string(PAD_EXPRESSIONS[choice]));
    // The triggers have a second entry for how far they're pressed.
    if (std::string_view(PAD_KEYS[i]).starts_with("Triggers/"))
    {
      Config::SetBase(PadKey(std::string(PAD_KEYS[i]) + "-Analog"),
                      std::string(PAD_EXPRESSIONS[choice]));
    }
  }
  if (controls.swapped == old.swapped)
    return;
  const std::string dpad = controls.swapped ? "`Circle Pad " : "`D-Pad ";
  const std::string stick = controls.swapped ? "`D-Pad " : "`Circle Pad ";
  for (const char* direction : DIRECTIONS)
  {
    Config::SetBase(PadKey(std::string("D-Pad/") + direction), dpad + direction + '`');
    Config::SetBase(PadKey(std::string("Main Stick/") + direction), stick + direction + '`');
  }
}
}  // namespace

Controls GetControls()
{
  Controls controls;
  controls.gamecube = GetGCControls();
  for (int layout = 0; layout < NUM_REMOTE_LAYOUTS; ++layout)
    controls.remotes[layout] = GetRemoteControls(layout);
  return controls;
}

void SetControls(const Controls& controls)
{
  SetGCControls(controls.gamecube);
  for (int layout = 0; layout < NUM_REMOTE_LAYOUTS; ++layout)
  {
    if (controls.remotes[layout] != GetRemoteControls(layout))
      SetRemoteControls(layout, controls.remotes[layout]);
  }
}

WiiController GetWiiController(const std::string& game_id)
{
  return static_cast<WiiController>(std::clamp(Config::Get(WiiControllerKey(game_id)), 0, 2));
}

void SetWiiController(const std::string& game_id, WiiController controller)
{
  Config::SetBase(WiiControllerKey(game_id), static_cast<int>(controller));
}

void ApplyWiiController(WiiController controller)
{
  s_wii_controller = controller;
  Wiimote::GetConfig()->SetSettingsFilter(FilterRemoteSettings);
}

void ResetToDefaults()
{
  SetDefaults();
  SetCPUClock(false, MAX_CPU_CLOCK);
  SetCPUClock(true, MAX_CPU_CLOCK);
  SetAudio(true);
  SetFrameskip(FRAMESKIP_AUTO);
  SetStretched(false);
  SetVISkip(false);
  SetFastSquareRoot(false);
  SetFastPhysics(false);
  SetBottomScreen(true);
  Config::Save();
}
}  // namespace Dolphin3DS::Settings
