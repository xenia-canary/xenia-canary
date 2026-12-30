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
#include <QEvent>

#include <cstdlib>
#include <memory>

#include "xenia/base/console_window.h"
#include "xenia/ui/qt/qt_ui_factory.h"
#include "xenia/ui/qt/qt_windowed_app_context.h"

int main(int argc, char** argv) {
  xe::ui::PrepareForQApplication();

  QApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
  QApplication application(argc, argv);
  QApplication::setQuitOnLastWindowClosed(false);
  xe::ui::SetUpQApplication();

  int result;

  {
    xe::ui::QtWindowedAppContext app_context;

    xe::ui::UIFactory::Set(xe::ui::CreateQtUIFactory());

    std::unique_ptr<xe::ui::WindowedApp> app =
        xe::ui::GetWindowedAppCreator()(app_context);

    if (!xe::ui::InitializeQtApp(*app, argc, argv)) {
      return EXIT_FAILURE;
    }

    if (app->OnInitialize()) {
      xe::ui::OnQtAppInitialized();
      xe::ConsoleWindow::OpenIfEnabled();
      result = app_context.RunMainQtLoop();
    } else {
      result = EXIT_FAILURE;
    }

    app->InvokeOnDestroy();
  }

  // Closed windows are deleted later, but the loop isn't running anymore.
  QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

  // Logging may still be needed in the destructors.
  xe::ui::ShutdownQtApp();

  return result;
}
