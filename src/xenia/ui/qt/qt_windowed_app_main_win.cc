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
#include <QFont>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <QStyle>

#include "xenia/base/main_win.h"
#include "xenia/base/platform_win.h"
#include "xenia/ui/unhandled_exception_win.h"

namespace xe {
namespace ui {

void PrepareForQApplication() { InstallUnhandledExceptionMessage(); }

void SetUpQApplication() {
  QIcon icon;

  // Qt only looks for a resource with another name.
  for (int size : {16, 32, 48, 64, 128, 256}) {
    HICON resource =
        static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), L"MAINICON",
                                      IMAGE_ICON, size, size, LR_DEFAULTCOLOR));

    if (resource) {
      icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(resource)));
      DestroyIcon(resource);
    }
  }

  QApplication::setWindowIcon(icon);

  // This style always draws the menu bar with 10 points.
  constexpr int kMenuBarPointSize = 10;
  QFont menu_font = QApplication::font("QMenu");

  if (QApplication::style()->name() == "windows11" &&
      menu_font.pointSize() < kMenuBarPointSize) {
    menu_font.setPointSize(kMenuBarPointSize);
    QApplication::setFont(menu_font, "QMenu");
  }
}

bool InitializeQtApp(const WindowedApp& app, int argc, char** argv) {
  if (!ParseWin32LaunchArguments(false, app.GetPositionalOptionsUsage(),
                                 app.GetPositionalOptions(), nullptr)) {
    return false;
  }

  InitializeWin32App(app.GetName());
  return true;
}

void OnQtAppInitialized() { RequestWin32HighPerformance(); }

void ShutdownQtApp() { ShutdownWin32App(); }

}  // namespace ui
}  // namespace xe
