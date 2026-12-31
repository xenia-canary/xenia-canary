/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_BASE_SYSTEM_H_
#define XENIA_BASE_SYSTEM_H_

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "xenia/base/platform.h"
#include "xenia/base/string.h"

namespace xe {

#if XE_PLATFORM_ANDROID
bool InitializeAndroidSystemForApplicationContext();
void ShutdownAndroidSystem();
#endif

#if XE_PLATFORM_GNU_LINUX
// Loads the SDL3 library at runtime, as xenia-base doesn't link it.
// Returns nullptr if it's unavailable, otherwise release it with dlclose.
void* LoadSDL3Library();
#endif

// The URL must include the protocol.
void LaunchWebBrowser(const std::string_view url);
void LaunchFileExplorer(const std::filesystem::path& path);

// Launches a new instance of the current executable with the exact same
// command line it was started with. Does NOT terminate the current process -
// callers should follow a successful call with their normal clean shutdown
// path (so config is saved, resources are released, etc. as usual). Returns
// false (without launching anything) if this isn't supported on the current
// platform - callers should fall back to asking the user to restart
// manually in that case.
bool RestartApplication();

bool SetProcessPriorityClass(const uint32_t priority_class);

constexpr std::string_view kBuildArchitectureName =
#if XE_ARCH_AMD64
    "x64";
#elif XE_ARCH_ARM64
    "ARM64";
#else
    "unknown";
#endif

std::string GetPlatformDescription();

// Determine if the Xbox Gamebar is enabled via the Windows registry
bool IsUseNexusForGameBarEnabled();

enum class SimpleMessageBoxType {
  Help,
  Warning,
  Error,
};

// This is expected to block the caller until the message box is closed.
void ShowSimpleMessageBox(SimpleMessageBoxType type, std::string_view message);

#if XE_PLATFORM_GNU_LINUX
// Blocking message box with the buttons given, shown left to right. Enter,
// Escape and closing the message box press the default button. Returns the
// index of the button pressed, or -1 if no message box could be shown.
int ShowMessageBox(SimpleMessageBoxType type, std::string_view title,
                   std::string_view message,
                   const std::vector<std::string>& buttons,
                   size_t default_button);
#endif

}  // namespace xe

#endif  // XENIA_BASE_SYSTEM_H_
