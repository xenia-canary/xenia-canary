/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_WINDOWED_APP_MAIN_H_
#define XENIA_UI_QT_QT_WINDOWED_APP_MAIN_H_

#include "xenia/ui/windowed_app.h"

namespace xe {
namespace ui {

void PrepareForQApplication();
void SetUpQApplication();
bool InitializeQtApp(const WindowedApp& app, int argc, char** argv);
void OnQtAppInitialized();
void ShutdownQtApp();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_WINDOWED_APP_MAIN_H_
