/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_WINDOW_H_
#define XENIA_UI_QT_QT_WINDOW_H_

#include <QBasicTimer>
#include <QPointF>

#include <QIcon>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

#include "xenia/base/platform.h"
#include "xenia/ui/window.h"

class QEvent;
class QInputMethodEvent;
class QKeyEvent;
class QMouseEvent;
class QSize;
class QString;
class QWheelEvent;

namespace xe {
namespace ui {

class QtWindow final : public Window {
 public:
  QtWindow(WindowedAppContext& app_context, const std::string_view title,
           uint32_t desired_logical_width, uint32_t desired_logical_height);
  ~QtWindow() override;

  void* GetNativeHandle() const override { return native_handle_; }
  QWidget* widget() const;

 protected:
  uint32_t GetLatestDpiImpl() const override;

  bool OpenImpl() override;
  void RequestCloseImpl() override;

  void ApplyNewFullscreen() override;
  void ApplyNewTitle() override;
  void ApplyNewDesiredLogicalSize() override;
  void LoadAndApplyIcon(const void* buffer, size_t size,
                        bool can_apply_state_in_current_phase) override;
  void ApplyNewMainMenu(MenuItem* old_main_menu) override;
  void CompleteMainMenuItemsUpdateImpl() override;
  // Mouse capture isn't needed, Qt captures it while a button is pressed.
  void ApplyNewCursorVisibility(
      CursorVisibility old_cursor_visibility) override;
  void FocusImpl() override;

  std::unique_ptr<Surface> CreateSurfaceImpl(
      Surface::TypeFlags allowed_types) override;
  void RequestPaintImpl() override;

 private:
  // The top-level window. It outlives the QtWindow if it's closed or destroyed
  // from within one of its own events.
  class MainWidget;
  class RenderWidget;
  class FullscreenMenuBar;

  QWidget* render_widget() const;

  // Implemented for each platform.
  void SetUpNativeWindow();
  void CleanUpNativeWindow();
  void HandleNativeEvent(const void* message);
  bool HandleRenderNativeEvent(const void* message, qintptr* result);
  void HandleStateChange();
  void WaitForRestoredSize();
  QSize UpdatePhysicalSize();
  bool HasNativeSpecialState() const;

  void HideAndDeleteWidgets();
  void HandleClose();

  void UpdateMenuBar();
  void UpdateFullscreenMenuBar(const QMouseEvent& event);
  bool SelectMenuItemByHotkey(const QKeyEvent& event) const;

  void HandleDeactivation();
  void HandleDpiChange();
  void RequestDesiredSize();
  void RequestSizeUpdate();
  void HandleSizeUpdate();
  void HandleFocusUpdate(bool has_focus);
  void HandleMonitorUpdate(bool old_monitor_potentially_disconnected);
  void HandlePaint();

  bool HandleKey(const QKeyEvent& event, bool is_down);
  void HandleText(VirtualKey virtual_key, const QString& text);
  void ReleasePressedKeys();
  void HandleMouse(const QMouseEvent& event);
  void HandleWheel(const QWheelEvent& event);

  void AutoHideCursor();
  void RevealAutoHiddenCursor();
  void UpdateCursor();

  bool HasSpecialState() const;
  void ResizeToDesiredLogicalSize();
  int GetMenuBarHeight(int width) const;

  MainWidget* main_widget_ = nullptr;
  RenderWidget* render_widget_ = nullptr;
  FullscreenMenuBar* fullscreen_menu_bar_ = nullptr;
  std::atomic<void*> native_handle_ = nullptr;
#if XE_PLATFORM_WIN32
  // HDEVNOTIFY.
  void* usb_device_notify_ = nullptr;
#endif

  QIcon icon_;

  uint32_t dpi_;
  QBasicTimer restore_timer_;
  bool desired_size_pending_ = false;
  std::atomic<bool> paint_requested_ = false;

  // The virtual keys of the pressed keys, by physical key.
  std::array<VirtualKey, 256> pressed_keys_ = {};

  bool cursor_auto_hidden_ = false;
  QBasicTimer cursor_auto_hide_timer_;
  QPointF last_mouse_screen_position_;
};

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_WINDOW_H_
