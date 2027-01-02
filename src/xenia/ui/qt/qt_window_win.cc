/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include <QRect>
#include <QSize>
#include <QWidget>

#include <memory>

#include "xenia/base/logging.h"
#include "xenia/ui/qt/qt_window.h"
#include "xenia/ui/surface_win.h"

// Must be included after platform_win.h.
#include <dbt.h>
#include <dwmapi.h>

namespace xe {
namespace ui {

// Qt rounds the sizes of the two windows separately with fractional scaling,
// which could leave a gap of one pixel.
static void AlignToPhysicalEdges(const QWidget& main_widget, HWND main_hwnd,
                                 const QWidget& render_widget,
                                 HWND render_hwnd) {
  RECT main_rect, render_rect;

  if (!GetClientRect(main_hwnd, &main_rect) ||
      !GetWindowRect(render_hwnd, &render_rect)) {
    return;
  }

  MapWindowPoints(HWND_DESKTOP, main_hwnd,
                  reinterpret_cast<POINT*>(&render_rect), 2);
  const QRect logical_rect = render_widget.geometry();
  RECT new_rect = render_rect;

  if (logical_rect.x() + logical_rect.width() == main_widget.width()) {
    new_rect.right = main_rect.right;
  }

  if (logical_rect.y() + logical_rect.height() == main_widget.height()) {
    new_rect.bottom = main_rect.bottom;
  }

  if (EqualRect(&new_rect, &render_rect)) {
    return;
  }

  SetWindowPos(render_hwnd, nullptr, new_rect.left, new_rect.top,
               new_rect.right - new_rect.left, new_rect.bottom - new_rect.top,
               SWP_NOZORDER | SWP_NOACTIVATE);
}

void QtWindow::SetUpNativeWindow() {
  HWND hwnd = static_cast<HWND>(native_handle_.load());

  // Square corners on Windows 11 to preserve all pixels of the guest output.
  DWM_WINDOW_CORNER_PREFERENCE window_corner_preference = DWMWCP_DONOTROUND;
  DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE,
                        &window_corner_preference,
                        sizeof(window_corner_preference));

  DEV_BROADCAST_DEVICEINTERFACE_W device_filter = {};
  device_filter.dbcc_size = sizeof(device_filter);
  device_filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
  usb_device_notify_ = RegisterDeviceNotificationW(
      hwnd, &device_filter,
      DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
}

void QtWindow::CleanUpNativeWindow() {
  if (usb_device_notify_) {
    UnregisterDeviceNotification(usb_device_notify_);
    usb_device_notify_ = nullptr;
  }
}

void QtWindow::HandleNativeEvent(const void* message) {
  const MSG& msg = *static_cast<const MSG*>(message);

  switch (msg.message) {
    case WM_DISPLAYCHANGE:
      HandleMonitorUpdate(true);
      break;
    case WM_DEVICECHANGE:
      if (msg.wParam == DBT_DEVICEARRIVAL ||
          msg.wParam == DBT_DEVICEREMOVECOMPLETE) {
        WindowDestructionReceiver destruction_receiver(this);
        OnUsbDeviceChanged(msg.wParam == DBT_DEVICEARRIVAL,
                           destruction_receiver);
      }

      break;
    case WM_GETDPISCALEDSIZE:
      // Qt already changes the size before WM_DPICHANGED.
      desired_size_pending_ = true;
      break;
    case WM_DPICHANGED:
      // Qt's own scaling of the size is off by a few pixels.
      RequestDesiredSize();
      break;
    case WM_SIZE:
      // With fractional scaling, Qt may round the new size to the old one.
      RequestSizeUpdate();
      break;
    default:
      break;
  }
}

bool QtWindow::HandleRenderNativeEvent(const void* message, qintptr* result) {
  const MSG& msg = *static_cast<const MSG*>(message);

  // Black until the first paint. Later paints may be dropped if nothing has
  // changed, so don't erase them.
  if (msg.message != WM_ERASEBKGND || HasSurface()) {
    return false;
  }

  RECT rect;

  if (!GetClientRect(msg.hwnd, &rect)) {
    return false;
  }

  FillRect(reinterpret_cast<HDC>(msg.wParam), &rect,
           static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
  *result = 1;
  return true;
}

void QtWindow::HandleStateChange() {
  // Moving to another screen makes Qt leave fullscreen, but without restoring
  // the frame. The size update enters it again.
  if (widget()->isFullScreen()) {
    OnDesiredFullscreenUpdate(true);
  }

  RequestSizeUpdate();
}

void QtWindow::WaitForRestoredSize() {}

QSize QtWindow::UpdatePhysicalSize() {
  HWND render_hwnd = reinterpret_cast<HWND>(render_widget()->winId());
  AlignToPhysicalEdges(*widget(), reinterpret_cast<HWND>(widget()->winId()),
                       *render_widget(), render_hwnd);

  RECT client_rect;

  if (GetClientRect(render_hwnd, &client_rect)) {
    return QSize(client_rect.right, client_rect.bottom);
  }

  return (QSizeF(render_widget()->size()) * render_widget()->devicePixelRatio())
      .toSize();
}

bool QtWindow::HasNativeSpecialState() const {
  // Qt reports the new size before it updates its own state.
  HWND hwnd = reinterpret_cast<HWND>(widget()->winId());
  return IsZoomed(hwnd) || IsIconic(hwnd);
}

std::unique_ptr<Surface> QtWindow::CreateSurfaceImpl(
    Surface::TypeFlags allowed_types) {
  if (allowed_types & Surface::kTypeFlag_Win32Hwnd) {
    return std::make_unique<Win32HwndSurface>(
        GetModuleHandleW(nullptr),
        reinterpret_cast<HWND>(render_widget()->winId()));
  }

  XELOGE("QtWindow: No supported surface type for the window system");
  return nullptr;
}

}  // namespace ui
}  // namespace xe
