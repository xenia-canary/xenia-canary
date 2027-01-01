/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_clipboard.h"

#include <gtk/gtk.h>

#include <QClipboard>
#include <QGuiApplication>

#include <string>

// Defines macros that conflict with Qt.
#include <X11/Xlib.h>

namespace xe {
namespace ui {

void StoreQtClipboard() {
  const QClipboard* qt_clipboard = QGuiApplication::clipboard();

  if (!qt_clipboard->ownsClipboard()) {
    return;
  }

  gdk_set_allowed_backends("x11");
  // GTK installs an error handler that quits on any X11 error.
  const XErrorHandler error_handler = XSetErrorHandler(nullptr);
  const bool is_gtk_initialized = gtk_init_check(nullptr, nullptr);
  XSetErrorHandler(error_handler);

  if (!is_gtk_initialized) {
    return;
  }

  const std::string text = qt_clipboard->text().toStdString();
  GtkClipboard* gtk_clipboard = gtk_clipboard_get(GDK_SELECTION_CLIPBOARD);
  gtk_clipboard_set_text(gtk_clipboard, text.c_str(), -1);
  gtk_clipboard_store(gtk_clipboard);
}

}  // namespace ui
}  // namespace xe
