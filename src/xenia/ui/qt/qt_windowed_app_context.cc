/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_windowed_app_context.h"

#include <QCoreApplication>
#include <QEvent>

#include <cstdlib>

#include "xenia/ui/qt/qt_clipboard.h"

namespace xe {
namespace ui {

void QtWindowedAppContext::NotifyUILoopOfPendingFunctions() {
  if (pending_functions_notified_.exchange(true)) {
    return;
  }

  QCoreApplication::postEvent(&pending_functions_receiver_,
                              new QEvent(QEvent::User));
}

void QtWindowedAppContext::PlatformQuitFromUIThread() {
  QCoreApplication::exit(EXIT_SUCCESS);
}

int QtWindowedAppContext::RunMainQtLoop() {
  // Quitting before the loop has started has no effect on it.
  if (HasQuitFromUIThread()) {
    return EXIT_SUCCESS;
  }

  int result = QCoreApplication::exec();

  StoreQtClipboard();
  QuitFromUIThread();

  return result;
}

bool QtWindowedAppContext::PendingFunctionsReceiver::event(QEvent* event) {
  if (event->type() != QEvent::User) {
    return QObject::event(event);
  }

  // Before executing, so that functions added meanwhile notify again.
  app_context_.pending_functions_notified_ = false;
  app_context_.ExecutePendingFunctionsFromUIThread();

  return true;
}

}  // namespace ui
}  // namespace xe
