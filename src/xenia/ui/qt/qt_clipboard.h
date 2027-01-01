/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_CLIPBOARD_H_
#define XENIA_UI_QT_QT_CLIPBOARD_H_

namespace xe {
namespace ui {

// Qt only does this in its destructors, which the emulator skips.
void StoreQtClipboard();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_CLIPBOARD_H_
