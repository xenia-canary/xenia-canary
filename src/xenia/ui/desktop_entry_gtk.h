/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_DESKTOP_ENTRY_GTK_H_
#define XENIA_UI_DESKTOP_ENTRY_GTK_H_

namespace xe {
namespace ui {

// Sets the window class and writes a hidden .desktop file and icon for it, so
// GNOME shows Xenia's icon. Call on the UI thread before creating any window.
void InstallDesktopEntry();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_DESKTOP_ENTRY_GTK_H_
