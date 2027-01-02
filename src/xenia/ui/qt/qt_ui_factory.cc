/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_ui_factory.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QString>

#include "xenia/base/platform.h"
#include "xenia/ui/qt/qt_clipboard.h"
#include "xenia/ui/qt/qt_file_picker.h"
#include "xenia/ui/qt/qt_menu_item.h"
#include "xenia/ui/qt/qt_window.h"

namespace xe {
namespace ui {

class QtUIFactory final : public UIFactory {
 public:
  std::unique_ptr<Window> MakeWindow(
      WindowedAppContext& app_context, std::string_view title,
      uint32_t desired_logical_width,
      uint32_t desired_logical_height) const override {
    return std::make_unique<QtWindow>(app_context, title, desired_logical_width,
                                      desired_logical_height);
  }

  std::unique_ptr<MenuItem> MakeMenuItem(
      MenuItem::Type type, const std::string& text, const std::string& hotkey,
      std::function<void()> callback) const override {
    return std::make_unique<QtMenuItem>(type, text, hotkey,
                                        std::move(callback));
  }

  std::unique_ptr<FilePicker> MakeFilePicker() const override {
#if XE_PLATFORM_WIN32
    // Unlike the one of Qt, it can select multiple directories.
    return CreatePlatformFilePicker();
#else
    return std::make_unique<QtFilePicker>();
#endif
  }

  bool has_clipboard() const override { return true; }

  void SetClipboardText(const char* text) const override {
    QGuiApplication::clipboard()->setText(QString::fromUtf8(text));
  }

  std::string GetClipboardText() const override {
    return QGuiApplication::clipboard()->text().toStdString();
  }

  void StoreClipboard() const override { StoreQtClipboard(); }
};

std::unique_ptr<UIFactory> CreateQtUIFactory() {
  return std::make_unique<QtUIFactory>();
}

}  // namespace ui
}  // namespace xe
