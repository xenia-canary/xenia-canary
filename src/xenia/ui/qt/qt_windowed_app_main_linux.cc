/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_windowed_app_main.h"

#include <QApplication>
#include <QIcon>
#include <QPixmap>

#include "embedded_icon.h"
#include "xenia/base/cvar.h"
#include "xenia/base/logging.h"
#include "xenia/ui/qt/qt_color_scheme_gtk.h"

namespace xe {
namespace ui {

void PrepareForQApplication() {
  qputenv("QT_QPA_PLATFORM", "xcb");

  // The window class and the file name in desktop_entry_linux.cc, so that
  // desktops find the icon.
  QApplication::setApplicationName("xenia_canary");
  QApplication::setDesktopFileName("xenia_canary-window");
}

void SetUpQApplication() {
  QIcon icon;

  for (size_t i = 0; i < embedded_icon::kAllCount; ++i) {
    const embedded_icon::Asset& asset = embedded_icon::kAll[i];
    QPixmap pixmap;

    if (pixmap.loadFromData(asset.data, uint(asset.size))) {
      icon.addPixmap(pixmap);
    }
  }

  QApplication::setWindowIcon(icon);
  FollowDesktopColorScheme();
}

bool InitializeQtApp(const WindowedApp& app, int argc, char** argv) {
  cvar::ParseLaunchArguments(argc, argv, app.GetPositionalOptionsUsage(),
                             app.GetPositionalOptions());

  InitializeLogging(app.GetName());
  return true;
}

void OnQtAppInitialized() {}

void ShutdownQtApp() { ShutdownLogging(); }

}  // namespace ui
}  // namespace xe
