/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_WINDOWED_APP_CONTEXT_H_
#define XENIA_UI_QT_QT_WINDOWED_APP_CONTEXT_H_

#include <QObject>

#include <atomic>

#include "xenia/ui/windowed_app_context.h"

namespace xe {
namespace ui {

class QtWindowedAppContext final : public WindowedAppContext {
 public:
  QtWindowedAppContext() : pending_functions_receiver_(*this) {}

  void NotifyUILoopOfPendingFunctions() override;

  void PlatformQuitFromUIThread() override;

  int RunMainQtLoop();

 private:
  class PendingFunctionsReceiver final : public QObject {
   public:
    explicit PendingFunctionsReceiver(QtWindowedAppContext& app_context)
        : app_context_(app_context) {}

    bool event(QEvent* event) override;

   private:
    QtWindowedAppContext& app_context_;
  };

  PendingFunctionsReceiver pending_functions_receiver_;
  std::atomic<bool> pending_functions_notified_ = false;
};

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_WINDOWED_APP_CONTEXT_H_
