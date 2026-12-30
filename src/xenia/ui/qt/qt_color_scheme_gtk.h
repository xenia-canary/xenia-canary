/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_COLOR_SCHEME_GTK_H_
#define XENIA_UI_QT_QT_COLOR_SCHEME_GTK_H_

namespace xe {
namespace ui {

// Qt takes the colors from the GTK theme, which doesn't follow the dark mode of
// the desktop on its own.
void FollowDesktopColorScheme();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_COLOR_SCHEME_GTK_H_
