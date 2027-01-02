/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_UI_FACTORY_H_
#define XENIA_UI_UI_FACTORY_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

#include "xenia/ui/file_picker.h"
#include "xenia/ui/menu_item.h"
#include "xenia/ui/window.h"
#include "xenia/ui/windowed_app_context.h"

namespace xe {
namespace ui {

class UIFactory {
 public:
  virtual ~UIFactory() = default;

  static const UIFactory& Get();

  static void Set(std::unique_ptr<UIFactory> factory);

  virtual std::unique_ptr<Window> MakeWindow(
      WindowedAppContext& app_context, std::string_view title,
      uint32_t desired_logical_width,
      uint32_t desired_logical_height) const = 0;

  virtual std::unique_ptr<MenuItem> MakeMenuItem(
      MenuItem::Type type, const std::string& text, const std::string& hotkey,
      std::function<void()> callback) const = 0;

  virtual std::unique_ptr<FilePicker> MakeFilePicker() const = 0;

  // Dear ImGui uses its own clipboard support otherwise.
  virtual bool has_clipboard() const { return false; }

  virtual void SetClipboardText(const char* text) const {}

  virtual std::string GetClipboardText() const { return ""; }

  virtual void StoreClipboard() const {}
};

std::unique_ptr<UIFactory> CreatePlatformUIFactory();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_UI_FACTORY_H_
