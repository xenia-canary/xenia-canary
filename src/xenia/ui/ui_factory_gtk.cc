/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/ui_factory.h"

#include <gtk/gtk.h>

#include "xenia/ui/window_gtk.h"

namespace xe {
namespace ui {

class GTKUIFactory final : public UIFactory {
 public:
  std::unique_ptr<Window> MakeWindow(
      WindowedAppContext& app_context, std::string_view title,
      uint32_t desired_logical_width,
      uint32_t desired_logical_height) const override {
    return std::make_unique<GTKWindow>(
        app_context, title, desired_logical_width, desired_logical_height);
  }

  std::unique_ptr<MenuItem> MakeMenuItem(
      MenuItem::Type type, const std::string& text, const std::string& hotkey,
      std::function<void()> callback) const override {
    return std::make_unique<GTKMenuItem>(type, text, hotkey,
                                         std::move(callback));
  }

  std::unique_ptr<FilePicker> MakeFilePicker() const override {
    return CreatePlatformFilePicker();
  }

  bool has_clipboard() const override { return true; }

  void SetClipboardText(const char* text) const override {
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gtk_clipboard_set_text(clipboard, text, -1);
  }

  std::string GetClipboardText() const override {
    GtkClipboard* clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
    gchar* clipboard_text = gtk_clipboard_wait_for_text(clipboard);
    std::string text = clipboard_text ? clipboard_text : "";
    g_free(clipboard_text);
    return text;
  }
};

std::unique_ptr<UIFactory> CreatePlatformUIFactory() {
  return std::make_unique<GTKUIFactory>();
}

}  // namespace ui
}  // namespace xe
