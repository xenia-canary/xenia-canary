/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_IMGUI_CRASH_DIALOG_H_
#define XENIA_UI_IMGUI_CRASH_DIALOG_H_

#include <string>
#include <utility>
#include <vector>

#include "third_party/imgui/imgui.h"
#include "xenia/ui/imgui_dialog.h"

namespace xe {
namespace ui {

struct CrashReport {
  std::string heading;
  std::string description;
  std::vector<std::pair<std::string, std::string>> details;
  std::string dump;
};

// Plain text of the heading, details and dump, for copying into a bug report.
std::string FormatCrashReport(const CrashReport& report);

class CrashDialog final : public ImGuiDialog {
 public:
  CrashDialog(ImGuiDrawer* imgui_drawer, CrashReport report);

  void OnDraw(ImGuiIO& io) override;

 private:
  static constexpr ImVec4 kHeadingColor = ImVec4(0.95f, 0.36f, 0.33f, 1.0f);
  static constexpr double kStatusDuration = 3.0;

  void DrawHeader(float width);
  void DrawDetails(float width);
  void DrawDump(float width, float font_size);
  void DrawFooter(bool first_draw);
  void ShowStatus(const char* text);

  static bool IsCancelPressed();

  CrashReport report_;
  std::string popup_id_;

  // Read-only, but ImGui wants a mutable buffer.
  std::string dump_buffer_;

  bool opened_ = false;

  const char* status_text_ = "";
  double status_until_ = 0.0;
};

ImGuiDialog* ShowCrashDialog(ImGuiDrawer* imgui_drawer, CrashReport report);

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_IMGUI_CRASH_DIALOG_H_
