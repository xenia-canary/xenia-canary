/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/native_crash_dialog.h"

#include <string>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/base/system.h"

namespace xe {
namespace ui {

std::string FormatNativeCrashDialogBody(const CrashReport& report) {
  std::string text = report.description;

  if (!text.empty() && !report.details.empty()) {
    text.append("\n\n");
  }

  for (const auto& [label, value] : report.details) {
    text.append(fmt::format("{}: {}\n", label, value));
  }

  return text;
}

std::string FormatNativeCrashDialogText(const CrashReport& report) {
  const std::string body = FormatNativeCrashDialogBody(report);

  if (body.empty()) {
    return report.heading;
  }

  return report.heading + "\n\n" + body;
}

void ShowNativeCrashDialog(const CrashReport& report, const Window* window) {
  if (ShowPlatformNativeCrashDialog(report, window)) {
    return;
  }

  ShowSimpleMessageBox(SimpleMessageBoxType::Error,
                       FormatNativeCrashDialogText(report));
}

}  // namespace ui
}  // namespace xe
