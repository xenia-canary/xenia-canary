/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_DESKTOP_ENTRY_LINUX_H_
#define XENIA_UI_DESKTOP_ENTRY_LINUX_H_

namespace xe {
namespace ui {

// Writes a hidden .desktop file and icon for the window, so GNOME shows its
// icon.
void InstallDesktopEntry();

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_DESKTOP_ENTRY_LINUX_H_
