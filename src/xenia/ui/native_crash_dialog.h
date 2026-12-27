/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_NATIVE_CRASH_DIALOG_H_
#define XENIA_UI_NATIVE_CRASH_DIALOG_H_

#include <string>

#include "xenia/ui/imgui_crash_dialog.h"

namespace xe {
namespace ui {

class Window;

// Blocking crash dialog drawn by the OS rather than ImGui, for when the host
// GPU (and thus the presenter that draws ImGui) is no longer usable. Can be
// called from any thread. Centred over the window if one is given.
void ShowNativeCrashDialog(const CrashReport& report,
                           const Window* window = nullptr);

// Implemented per platform. Returns false if no dialog could be shown.
bool ShowPlatformNativeCrashDialog(const CrashReport& report,
                                   const Window* window);

std::string FormatNativeCrashDialogBody(const CrashReport& report);
std::string FormatNativeCrashDialogText(const CrashReport& report);

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_NATIVE_CRASH_DIALOG_H_
