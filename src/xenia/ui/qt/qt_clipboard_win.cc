/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_clipboard.h"

#include <QClipboard>
#include <QGuiApplication>

#include "xenia/base/platform_win.h"

// Must be included after platform_win.h.
#include <ole2.h>

namespace xe {
namespace ui {

void StoreQtClipboard() {
  if (QGuiApplication::clipboard()->ownsClipboard()) {
    OleFlushClipboard();
  }
}

}  // namespace ui
}  // namespace xe
