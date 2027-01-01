/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_window.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QCursor>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFocusEvent>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMainWindow>
#include <QMenuBar>
#include <QMimeData>
#include <QMouseEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QScreen>
#include <QSize>
#include <QString>
#include <QTimerEvent>
#include <QUrl>
#include <QWheelEvent>
#include <QWidget>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>

#include "xenia/base/filesystem.h"
#include "xenia/base/logging.h"
#include "xenia/ui/qt/qt_menu_item.h"
#include "xenia/ui/qt/qt_virtual_key.h"

namespace xe {
namespace ui {

static constexpr uint32_t kMediumDpi = 96;

static uint32_t GetDpiFromRatio(qreal device_pixel_ratio) {
  return uint32_t(qRound(device_pixel_ratio * kMediumDpi));
}

class QtWindow::MainWidget final : public QMainWindow {
 public:
  explicit MainWidget(QtWindow& window) : window_(&window) {
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this]() {
      if (window_) {
        window_->HandleMonitorUpdate(true);
      }
    });
  }

  void Detach() { window_ = nullptr; }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QMainWindow::resizeEvent(event);

    if (window_ && window_->restore_timer_.isActive()) {
      window_->WaitForRestoredSize();
    }
  }

  void closeEvent(QCloseEvent* event) override {
    if (window_) {
      window_->HandleClose();
    }

    event->accept();
  }

  void changeEvent(QEvent* event) override {
    QMainWindow::changeEvent(event);

    if (window_ && event->type() == QEvent::WindowStateChange) {
      window_->HandleStateChange();
    }

    // On Windows, isActiveWindow may still be true while a dialog is opening.
    if (window_ && event->type() == QEvent::ActivationChange &&
        QApplication::activeWindow() != this) {
      window_->HandleDeactivation();
    }
  }

  void moveEvent(QMoveEvent* event) override {
    QMainWindow::moveEvent(event);

    if (window_) {
      window_->HandleMonitorUpdate(false);
    }
  }

  bool nativeEvent(const QByteArray& event_type, void* message,
                   qintptr* result) override {
    if (window_) {
      window_->HandleNativeEvent(message);
    }

    return QMainWindow::nativeEvent(event_type, message, result);
  }

 private:
  QtWindow* window_;
};

class QtWindow::FullscreenMenuBar final : public QMenuBar {
 public:
  explicit FullscreenMenuBar(QWidget* parent) : QMenuBar(parent) {
    setAttribute(Qt::WA_NativeWindow);
    setNativeMenuBar(false);
    setAutoFillBackground(true);
    hide();
  }

  void HideIfUnused() {
    if (!QApplication::activePopupWidget() &&
        !rect().contains(mapFromGlobal(QCursor::pos()))) {
      hide();
    }
  }

 protected:
  void leaveEvent(QEvent* event) override {
    QMenuBar::leaveEvent(event);
    HideIfUnused();
  }
};

class QtWindow::RenderWidget final : public QWidget {
 public:
  static const QEvent::Type kPaintEvent;
  static const QEvent::Type kSizeUpdateEvent;
  static const QEvent::Type kFileDropEvent;

  RenderWidget(QtWindow& window, QWidget* parent)
      : QWidget(parent), window_(&window) {
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_InputMethodEnabled);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAcceptDrops(true);
  }

  void Detach() { window_ = nullptr; }

  QPaintEngine* paintEngine() const override { return nullptr; }

 protected:
  bool event(QEvent* event) override {
    if (!window_) {
      return QWidget::event(event);
    }

    if (event->type() == kPaintEvent) {
      window_->HandlePaint();
      return true;
    }

    if (event->type() == kSizeUpdateEvent) {
      if (window_->IsFullscreen() && !window_->main_widget_->isFullScreen()) {
        window_->ApplyNewFullscreen();
      }

      if (window_ && window_->desired_size_pending_ &&
          !window_->HasSpecialState()) {
        window_->ResizeToDesiredLogicalSize();
      }

      if (window_) {
        window_->HandleSizeUpdate();
      }

      return true;
    }

    if (event->type() == kFileDropEvent) {
      FileDropEvent e(window_, static_cast<QueuedFileDrop*>(event)->path);
      WindowDestructionReceiver destruction_receiver(window_);
      window_->OnFileDrop(e, destruction_receiver);
      return true;
    }

    switch (event->type()) {
      case QEvent::DevicePixelRatioChange:
        window_->HandleDpiChange();
        break;
      case QEvent::KeyPress:
      case QEvent::KeyRelease: {
        // Not in keyPressEvent, as QWidget would use Tab to move the focus.
        const bool is_handled =
            window_->HandleKey(*static_cast<const QKeyEvent*>(event),
                               event->type() == QEvent::KeyPress);
        event->setAccepted(is_handled);
        return true;
      }
      default:
        break;
    }

    return QWidget::event(event);
  }

  bool nativeEvent(const QByteArray& event_type, void* message,
                   qintptr* result) override {
    return window_ && window_->HandleRenderNativeEvent(message, result);
  }

  void inputMethodEvent(QInputMethodEvent* event) override {
    if (window_ && !event->commitString().isEmpty()) {
      window_->HandleText(VirtualKey::kNone, event->commitString());
    }

    event->accept();
  }

  void mousePressEvent(QMouseEvent* event) override { HandleMouse(event); }
  void mouseReleaseEvent(QMouseEvent* event) override { HandleMouse(event); }
  void mouseMoveEvent(QMouseEvent* event) override { HandleMouse(event); }
  void mouseDoubleClickEvent(QMouseEvent* event) override {
    HandleMouse(event);
  }

  void wheelEvent(QWheelEvent* event) override {
    if (window_) {
      window_->HandleWheel(*event);
    }

    event->accept();
  }

  void timerEvent(QTimerEvent* event) override {
    if (window_ && event->timerId() == window_->restore_timer_.timerId()) {
      window_->restore_timer_.stop();
      window_->RequestSizeUpdate();
      return;
    }

    if (window_ &&
        event->timerId() == window_->cursor_auto_hide_timer_.timerId()) {
      window_->AutoHideCursor();
      return;
    }

    QWidget::timerEvent(event);
  }

  void dragEnterEvent(QDragEnterEvent* event) override {
    if (!GetDroppedPath(*event->mimeData()).empty()) {
      event->acceptProposedAction();
    }
  }

  void dropEvent(QDropEvent* event) override {
    std::filesystem::path path = GetDroppedPath(*event->mimeData());

    if (path.empty()) {
      return;
    }

    event->acceptProposedAction();
    // Later, as the program the file comes from waits for this event.
    QCoreApplication::postEvent(this, new QueuedFileDrop(std::move(path)));
  }

  void paintEvent(QPaintEvent* event) override {
    if (window_) {
      window_->RequestPaint();
    }
  }

  void resizeEvent(QResizeEvent* event) override {
    if (window_) {
      window_->HandleSizeUpdate();
    }
  }

  void focusInEvent(QFocusEvent* event) override {
    if (!window_) {
      return;
    }

    window_->fullscreen_menu_bar_->HideIfUnused();
    window_->HandleFocusUpdate(true);
  }

  void focusOutEvent(QFocusEvent* event) override {
    if (window_) {
      window_->ReleasePressedKeys();
    }
  }

 private:
  struct QueuedFileDrop final : public QEvent {
    explicit QueuedFileDrop(std::filesystem::path path)
        : QEvent(kFileDropEvent), path(std::move(path)) {}

    std::filesystem::path path;
  };

  static std::filesystem::path GetDroppedPath(const QMimeData& mime_data) {
    const QList<QUrl> urls = mime_data.urls();

    if (urls.isEmpty() || !urls.first().isLocalFile()) {
      return {};
    }

    return xe::to_path(urls.first().toLocalFile().toStdU16String());
  }

  void HandleMouse(QMouseEvent* event) {
    if (window_) {
      window_->HandleMouse(*event);
    }

    event->accept();
  }

  QtWindow* window_;
};

const QEvent::Type QtWindow::RenderWidget::kPaintEvent =
    QEvent::Type(QEvent::registerEventType());
const QEvent::Type QtWindow::RenderWidget::kSizeUpdateEvent =
    QEvent::Type(QEvent::registerEventType());
const QEvent::Type QtWindow::RenderWidget::kFileDropEvent =
    QEvent::Type(QEvent::registerEventType());

QtWindow::QtWindow(WindowedAppContext& app_context,
                   const std::string_view title, uint32_t desired_logical_width,
                   uint32_t desired_logical_height)
    : Window(app_context, title, desired_logical_width, desired_logical_height),
      icon_(QApplication::windowIcon()),
      dpi_(GetDpiFromRatio(qGuiApp->devicePixelRatio())) {}

QtWindow::~QtWindow() {
  EnterDestructor();
  HideAndDeleteWidgets();
}

QWidget* QtWindow::widget() const { return main_widget_; }

QWidget* QtWindow::render_widget() const { return render_widget_; }

uint32_t QtWindow::GetLatestDpiImpl() const { return dpi_; }

bool QtWindow::OpenImpl() {
  main_widget_ = new MainWidget(*this);
  render_widget_ = new RenderWidget(*this, main_widget_);
  main_widget_->setCentralWidget(render_widget_);
  fullscreen_menu_bar_ = new FullscreenMenuBar(main_widget_);
  main_widget_->setWindowTitle(QString::fromStdString(GetTitle()));
  main_widget_->setWindowIcon(icon_);

  UpdateMenuBar();
  // Before creating the native window, which Qt centers with its current size.
  ResizeToDesiredLogicalSize();
  native_handle_ = reinterpret_cast<void*>(main_widget_->winId());

  SetUpNativeWindow();

  if (IsFullscreen()) {
    main_widget_->showFullScreen();
  } else {
    main_widget_->show();
  }

  if (!render_widget_) {
    return true;
  }

  render_widget_->setFocus();

  dpi_ = GetDpiFromRatio(render_widget_->devicePixelRatio());
  HandleSizeUpdate();
  HandleFocusUpdate(render_widget_->hasFocus());

  last_mouse_screen_position_ = QCursor::pos();
  cursor_auto_hidden_ = true;
  UpdateCursor();

  return true;
}

void QtWindow::RequestCloseImpl() { main_widget_->close(); }

void QtWindow::HideAndDeleteWidgets() {
  if (!main_widget_) {
    return;
  }

  restore_timer_.stop();
  cursor_auto_hide_timer_.stop();
  pressed_keys_.fill(VirtualKey::kNone);

  CleanUpNativeWindow();

  MainWidget* main_widget = main_widget_;
  main_widget->Detach();
  render_widget_->Detach();
  main_widget_ = nullptr;
  render_widget_ = nullptr;
  fullscreen_menu_bar_ = nullptr;
  native_handle_ = nullptr;

  main_widget->hide();
  main_widget->deleteLater();
}

void QtWindow::HandleClose() {
  {
    WindowDestructionReceiver destruction_receiver(this);
    OnBeforeClose(destruction_receiver);

    if (destruction_receiver.IsWindowDestroyed()) {
      return;
    }
  }

  HideAndDeleteWidgets();
  desired_size_pending_ = false;
  paint_requested_ = false;
  OnAfterClose();
}

void QtWindow::ApplyNewFullscreen() {
  if (!IsFullscreen()) {
    // The restored size doesn't include the menu bar.
    desired_size_pending_ = true;
  }

  UpdateMenuBar();

  // Toggling only this flag restores the maximized state after fullscreen.
  main_widget_->setWindowState(main_widget_->windowState().setFlag(
      Qt::WindowFullScreen, IsFullscreen()));

  if (main_widget_ && !IsFullscreen()) {
    WaitForRestoredSize();
    RequestDesiredSize();
  }
}

void QtWindow::ApplyNewTitle() {
  main_widget_->setWindowTitle(QString::fromStdString(GetTitle()));
}

void QtWindow::LoadAndApplyIcon(const void* buffer, size_t size,
                                bool can_apply_state_in_current_phase) {
  QIcon new_icon = QApplication::windowIcon();

  if (buffer && size) {
    QPixmap pixmap;

    if (!pixmap.loadFromData(static_cast<const uchar*>(buffer), uint(size))) {
      XELOGW("Failed to decode the window icon");
      return;
    }

    new_icon = QIcon(pixmap);
  }

  icon_ = new_icon;

  if (main_widget_) {
    main_widget_->setWindowIcon(icon_);
  }
}

void QtWindow::ApplyNewDesiredLogicalSize() {
  if (HasSpecialState()) {
    desired_size_pending_ = true;
    return;
  }

  ResizeToDesiredLogicalSize();
}

void QtWindow::ApplyNewCursorVisibility(
    CursorVisibility old_cursor_visibility) {
  cursor_auto_hide_timer_.stop();
  last_mouse_screen_position_ = QCursor::pos();
  cursor_auto_hidden_ = true;
  UpdateCursor();
}

void QtWindow::FocusImpl() {
  main_widget_->activateWindow();
  render_widget_->setFocus();
}

void QtWindow::ApplyNewMainMenu(MenuItem* old_main_menu) { UpdateMenuBar(); }

void QtWindow::CompleteMainMenuItemsUpdateImpl() { UpdateMenuBar(); }

void QtWindow::UpdateMenuBar() {
  const auto* main_menu = static_cast<const QtMenuItem*>(GetMainMenu());
  QList<QAction*> actions;

  if (main_menu) {
    actions = main_menu->GetChildActions();
  }

  QMenuBar* menu_bar = main_widget_->menuBar();

  if (menu_bar->actions() != actions) {
    menu_bar->clear();
    menu_bar->addActions(actions);
  }

  // Alt would still move the focus to a menu bar with only disabled menus.
  menu_bar->setEnabled(std::ranges::any_of(
      actions, [](const QAction* action) { return action->isEnabled(); }));
  menu_bar->setVisible(!actions.isEmpty() && !IsFullscreen());
  fullscreen_menu_bar_->hide();
}

void QtWindow::UpdateFullscreenMenuBar(const QMouseEvent& event) {
  if (fullscreen_menu_bar_->isVisible()) {
    fullscreen_menu_bar_->HideIfUnused();
    return;
  }

  const QMenuBar* menu_bar = main_widget_->menuBar();

  if (!IsFullscreen() || !HasFocus() || event.position().y() >= 1.0 ||
      event.buttons() != Qt::NoButton ||
      GetCursorVisibility() == CursorVisibility::kHidden ||
      menu_bar->actions().isEmpty() || !menu_bar->isEnabled()) {
    return;
  }

  fullscreen_menu_bar_->clear();
  fullscreen_menu_bar_->addActions(menu_bar->actions());
  fullscreen_menu_bar_->resize(main_widget_->width(),
                               fullscreen_menu_bar_->sizeHint().height());
  fullscreen_menu_bar_->raise();
  fullscreen_menu_bar_->show();
}

bool QtWindow::SelectMenuItemByHotkey(const QKeyEvent& event) const {
  const QString text = event.text();

  if (!text.isEmpty() && text.front().isPrint()) {
    return false;
  }

  const auto* main_menu = static_cast<const QtMenuItem*>(GetMainMenu());

  return main_menu &&
         main_menu->SelectByHotkey(QKeySequence(event.keyCombination()));
}

void QtWindow::RequestPaintImpl() {
  if (paint_requested_.exchange(true)) {
    return;
  }

  // Not via QWidget::update, which waits for the next frame of Qt.
  QCoreApplication::postEvent(render_widget_,
                              new QEvent(RenderWidget::kPaintEvent),
                              Qt::LowEventPriority);
}

void QtWindow::HandlePaint() {
  // Before painting, as it may request the next paint.
  paint_requested_ = false;
  OnPaint();
}

void QtWindow::HandleDeactivation() {
  fullscreen_menu_bar_->hide();
  // The menu bar may have the focus, and would get it back later.
  render_widget_->setFocus();
  HandleFocusUpdate(false);
}

void QtWindow::HandleDpiChange() {
  dpi_ = GetDpiFromRatio(render_widget_->devicePixelRatio());

  RequestSizeUpdate();

  UISetupEvent e(this);
  WindowDestructionReceiver destruction_receiver(this);
  OnDpiChanged(e, destruction_receiver);
}

void QtWindow::RequestDesiredSize() {
  desired_size_pending_ = true;
  RequestSizeUpdate();
}

void QtWindow::RequestSizeUpdate() {
  if (render_widget_) {
    QCoreApplication::postEvent(render_widget_,
                                new QEvent(RenderWidget::kSizeUpdateEvent));
  }
}

void QtWindow::HandleSizeUpdate() {
  const bool has_special_state = HasSpecialState();

  if (main_widget_->isMinimized()) {
    return;
  }

  if (!has_special_state && !desired_size_pending_) {
    const int width = main_widget_->width();
    const int height = main_widget_->height() - GetMenuBarHeight(width);
    OnDesiredLogicalSizeUpdate(uint32_t(std::max(width, 0)),
                               uint32_t(std::max(height, 0)));
  }

  const QSize physical_size = UpdatePhysicalSize();
  WindowDestructionReceiver destruction_receiver(this);
  OnActualSizeUpdate(uint32_t(std::max(physical_size.width(), 0)),
                     uint32_t(std::max(physical_size.height(), 0)),
                     has_special_state ? WindowResizeAction::kAutoMaximize
                                       : WindowResizeAction::kManual,
                     destruction_receiver);
}

void QtWindow::HandleFocusUpdate(bool has_focus) {
  WindowDestructionReceiver destruction_receiver(this);

  if (!has_focus) {
    ReleasePressedKeys();

    if (destruction_receiver.IsWindowDestroyed()) {
      return;
    }
  }

  OnFocusUpdate(has_focus, destruction_receiver);

  if (destruction_receiver.IsWindowDestroyed()) {
    return;
  }

  UpdateCursor();
}

// Qt also has text for keys that don't type any on Windows, such as Delete or
// Ctrl with a digit.
static bool IsTypedText(const QString& text, VirtualKey virtual_key,
                        bool is_ctrl_pressed, bool is_alt_pressed) {
  if (text.isEmpty() || virtual_key == VirtualKey::kDelete) {
    return false;
  }

  // AltGr is Ctrl and Alt on Windows.
  if (!is_ctrl_pressed || is_alt_pressed) {
    return true;
  }

  const bool is_digit =
      virtual_key >= VirtualKey::k0 && virtual_key <= VirtualKey::k9;
  return !is_digit && text[0] < u' ';
}

bool QtWindow::HandleKey(const QKeyEvent& event, bool is_down) {
  // X11 also repeats the releases.
  if (!is_down && event.isAutoRepeat()) {
    return true;
  }

  const int key = event.key();
  const Qt::KeyboardModifiers modifiers = event.modifiers();
  bool is_shift_pressed = modifiers & Qt::ShiftModifier;
  bool is_ctrl_pressed = modifiers & Qt::ControlModifier;
  const bool is_alt_pressed = modifiers & Qt::AltModifier;
  const VirtualKey virtual_key = GetVirtualKey(event);
  const VirtualKey physical_key = GetPhysicalVirtualKey(event);
  const size_t key_index = size_t(physical_key);
  const bool is_known_key =
      virtual_key != VirtualKey::kNone && key_index < pressed_keys_.size();

  // Alt is for the desktop and the menus, such as with Alt+F4. AltGr, which is
  // Ctrl and Alt on Windows, types characters.
  if (is_down && !is_ctrl_pressed && (is_alt_pressed || key == Qt::Key_Alt)) {
    return false;
  }

  if (key == Qt::Key_Shift) {
    is_shift_pressed = is_down;
  } else if (key == Qt::Key_Control) {
    is_ctrl_pressed = is_down;
  }

  bool is_handled = false;

  if (is_known_key) {
    const bool was_pressed = pressed_keys_[key_index] != VirtualKey::kNone;

    if (!is_down && !was_pressed) {
      return false;
    }

    pressed_keys_[key_index] = is_down ? virtual_key : VirtualKey::kNone;

    KeyEvent e(this, virtual_key, 1, was_pressed, is_shift_pressed,
               is_ctrl_pressed, is_alt_pressed, IsCapsLockOn(event));
    e.set_physical_key(physical_key);
    WindowDestructionReceiver destruction_receiver(this);

    if (is_down) {
      OnKeyDown(e, destruction_receiver);
    } else {
      OnKeyUp(e, destruction_receiver);
    }

    is_handled = e.is_handled();

    if (destruction_receiver.IsWindowDestroyed() || !render_widget_) {
      return is_handled;
    }

    if (is_down && !was_pressed && !is_handled) {
      is_handled = SelectMenuItemByHotkey(event);
    }
  }

  // After the key, as the keyboard driver adds the character to it.
  if (is_down &&
      IsTypedText(event.text(), virtual_key, is_ctrl_pressed, is_alt_pressed)) {
    HandleText(virtual_key, event.text());
  }

  return is_handled;
}

void QtWindow::HandleText(VirtualKey virtual_key, const QString& text) {
  WindowDestructionReceiver destruction_receiver(this);

  for (const QChar character : QString(text)) {
    KeyEvent e(this, virtual_key, 1, false, false, false, false, false);
    e.set_unicode(character.unicode());
    OnKeyChar(e, destruction_receiver);

    if (destruction_receiver.IsWindowDestroyed() || !render_widget_) {
      return;
    }
  }
}

void QtWindow::ReleasePressedKeys() {
  WindowDestructionReceiver destruction_receiver(this);

  for (size_t i = 0; i < pressed_keys_.size(); ++i) {
    const VirtualKey virtual_key = pressed_keys_[i];

    if (virtual_key == VirtualKey::kNone) {
      continue;
    }

    pressed_keys_[i] = VirtualKey::kNone;
    KeyEvent e(this, virtual_key, 1, true, false, false, false, false);
    e.set_physical_key(VirtualKey(i));
    OnKeyUp(e, destruction_receiver);

    if (destruction_receiver.IsWindowDestroyed()) {
      return;
    }
  }
}

void QtWindow::HandleMouse(const QMouseEvent& event) {
  // Moves are also sent without actual movement, such as when the window
  // changes below the cursor.
  if (event.type() != QEvent::MouseMove ||
      event.globalPosition() != last_mouse_screen_position_) {
    last_mouse_screen_position_ = event.globalPosition();
    RevealAutoHiddenCursor();
    UpdateFullscreenMenuBar(event);
  }

  MouseEvent::Button button = MouseEvent::Button::kNone;

  switch (event.button()) {
    case Qt::LeftButton:
      button = MouseEvent::Button::kLeft;
      break;
    case Qt::RightButton:
      button = MouseEvent::Button::kRight;
      break;
    case Qt::MiddleButton:
      button = MouseEvent::Button::kMiddle;
      break;
    case Qt::BackButton:
      button = MouseEvent::Button::kX1;
      break;
    case Qt::ForwardButton:
      button = MouseEvent::Button::kX2;
      break;
    default:
      break;
  }

  const QPointF position =
      event.position() * render_widget_->devicePixelRatio();
  MouseEvent e(this, button, qRound(position.x()), qRound(position.y()));
  WindowDestructionReceiver destruction_receiver(this);

  switch (event.type()) {
    case QEvent::MouseButtonPress:
      OnMouseDown(e, destruction_receiver);
      break;
    case QEvent::MouseButtonDblClick: {
      OnMouseDown(e, destruction_receiver);

      if (destruction_receiver.IsWindowDestroyed()) {
        return;
      }

      MouseEvent double_click(this, button, e.x(), e.y());
      OnMouseDoubleClick(double_click, destruction_receiver);
    } break;
    case QEvent::MouseButtonRelease:
      OnMouseUp(e, destruction_receiver);
      break;
    default:
      OnMouseMove(e, destruction_receiver);
      break;
  }
}

void QtWindow::HandleWheel(const QWheelEvent& event) {
  static_assert(MouseEvent::kScrollPerDetent ==
                QWheelEvent::DefaultDeltasPerStep);

  const QPointF position =
      event.position() * render_widget_->devicePixelRatio();
  // Positive is to the left in Qt.
  MouseEvent e(this, MouseEvent::Button::kNone, qRound(position.x()),
               qRound(position.y()), -event.angleDelta().x(),
               event.angleDelta().y());
  WindowDestructionReceiver destruction_receiver(this);
  OnMouseWheel(e, destruction_receiver);
}

void QtWindow::AutoHideCursor() {
  cursor_auto_hide_timer_.stop();
  cursor_auto_hidden_ = true;
  UpdateCursor();
}

void QtWindow::RevealAutoHiddenCursor() {
  if (GetCursorVisibility() != CursorVisibility::kAutoHidden) {
    return;
  }

  cursor_auto_hidden_ = false;
  cursor_auto_hide_timer_.start(int(kDefaultCursorAutoHideMilliseconds),
                                render_widget_);
  UpdateCursor();
}

void QtWindow::UpdateCursor() {
  if (!render_widget_) {
    return;
  }

  const CursorVisibility visibility = GetCursorVisibility();
  const bool is_hidden =
      visibility == CursorVisibility::kHidden ||
      (visibility == CursorVisibility::kAutoHidden && cursor_auto_hidden_);

  if (is_hidden && HasFocus()) {
    render_widget_->setCursor(Qt::BlankCursor);
  } else {
    render_widget_->unsetCursor();
  }
}

void QtWindow::HandleMonitorUpdate(bool old_monitor_potentially_disconnected) {
  MonitorUpdateEvent e(this, old_monitor_potentially_disconnected);
  OnMonitorUpdate(e);
}

bool QtWindow::HasSpecialState() const {
  if (IsFullscreen() || restore_timer_.isActive() || HasNativeSpecialState()) {
    return true;
  }

  return main_widget_->windowState() &
         (Qt::WindowMaximized | Qt::WindowMinimized | Qt::WindowFullScreen);
}

void QtWindow::ResizeToDesiredLogicalSize() {
  desired_size_pending_ = false;
  // The size of the render widget may be outdated after a DPI change.
  const int width = int(GetDesiredLogicalWidth());
  main_widget_->resize(
      width, int(GetDesiredLogicalHeight()) + GetMenuBarHeight(width));
}

int QtWindow::GetMenuBarHeight(int width) const {
  const QMenuBar* menu_bar = main_widget_->menuBar();
  return menu_bar->isHidden() ? 0 : menu_bar->heightForWidth(width);
}

}  // namespace ui
}  // namespace xe
