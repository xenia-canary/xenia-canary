/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <QGuiApplication>
#include <QSize>
#include <QWidget>

#include <memory>

#include "xenia/base/logging.h"
#include "xenia/ui/qt/qt_window.h"
#include "xenia/ui/surface_gnulinux.h"

namespace xe {
namespace ui {

void QtWindow::SetUpNativeWindow() {}

void QtWindow::CleanUpNativeWindow() {}

void QtWindow::HandleNativeEvent(const void* message) {}

bool QtWindow::HandleRenderNativeEvent(const void* message, qintptr* result) {
  return false;
}

void QtWindow::HandleStateChange() {
  const bool is_fullscreen = widget()->isFullScreen();

  if (IsFullscreen() && !is_fullscreen) {
    desired_size_pending_ = true;
    WaitForRestoredSize();
  }

  OnDesiredFullscreenUpdate(is_fullscreen);
  UpdateMenuBar();

  RequestSizeUpdate();
}

void QtWindow::WaitForRestoredSize() {
  // The window manager restores the size and the position in several steps, and
  // a size set before the last one would break them.
  restore_timer_.start(200, render_widget());
}

QSize QtWindow::UpdatePhysicalSize() {
  return (QSizeF(render_widget()->size()) * render_widget()->devicePixelRatio())
      .toSize();
}

bool QtWindow::HasNativeSpecialState() const { return false; }

std::unique_ptr<Surface> QtWindow::CreateSurfaceImpl(
    Surface::TypeFlags allowed_types) {
  if (allowed_types & Surface::kTypeFlag_XcbWindow) {
    if (auto* x11 =
            qGuiApp->nativeInterface<QNativeInterface::QX11Application>()) {
      return std::make_unique<XcbWindowSurface>(
          x11->connection(), xcb_window_t(render_widget()->winId()));
    }
  }

  XELOGE("QtWindow: No supported surface type for the window system");
  return nullptr;
}

}  // namespace ui
}  // namespace xe
