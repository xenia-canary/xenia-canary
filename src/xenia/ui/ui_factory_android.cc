/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/ui_factory.h"

#include "xenia/ui/window_android.h"

namespace xe {
namespace ui {

class AndroidUIFactory final : public UIFactory {
 public:
  std::unique_ptr<Window> MakeWindow(
      WindowedAppContext& app_context, std::string_view title,
      uint32_t desired_logical_width,
      uint32_t desired_logical_height) const override {
    return std::make_unique<AndroidWindow>(
        app_context, title, desired_logical_width, desired_logical_height);
  }

  std::unique_ptr<MenuItem> MakeMenuItem(
      MenuItem::Type type, const std::string& text, const std::string& hotkey,
      std::function<void()> callback) const override {
    return std::make_unique<AndroidMenuItem>(type, text, hotkey,
                                             std::move(callback));
  }

  std::unique_ptr<FilePicker> MakeFilePicker() const override {
    return CreatePlatformFilePicker();
  }
};

std::unique_ptr<UIFactory> CreatePlatformUIFactory() {
  return std::make_unique<AndroidUIFactory>();
}

}  // namespace ui
}  // namespace xe
