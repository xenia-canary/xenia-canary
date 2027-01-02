/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_menu_item.h"

#include <QObject>
#include <QString>

#include <algorithm>
#include <utility>

namespace xe {
namespace ui {

QtMenuItem::QtMenuItem(Type type, const std::string& text,
                       const std::string& hotkey,
                       std::function<void()> callback)
    : MenuItem(type, text, hotkey, std::move(callback)) {
  QString label = QString::fromStdString(text);

  switch (type) {
    case Type::kNormal:
      break;
    case Type::kPopup:
      menu_ = std::make_unique<QMenu>(label);
      QObject::connect(menu_.get(), &QMenu::aboutToShow, menu_.get(),
                       [this]() { UpdateToggles(); });
      break;
    case Type::kSeparator:
      action_ = std::make_unique<QAction>();
      action_->setSeparator(true);
      break;
    case Type::kString:
      if (!hotkey.empty()) {
        label += "      \t" + QString::fromStdString(hotkey);
      }

      action_ = std::make_unique<QAction>(label);
      // Queued, as the callback may delete the menu, which is still closing.
      QObject::connect(
          action_.get(), &QAction::triggered, action_.get(),
          [this]() { OnSelected(); }, Qt::QueuedConnection);
      break;
  }
}

void QtMenuItem::SetEnabled(bool enabled) {
  for (QAction* child_action : GetChildActions()) {
    child_action->setEnabled(enabled);
  }
}

QList<QAction*> QtMenuItem::GetChildActions() const {
  QList<QAction*> actions;

  for (const MenuItemPtr& child_item : children_) {
    if (QAction* child_action =
            static_cast<const QtMenuItem*>(child_item.get())->action()) {
      actions.append(child_action);
    }
  }

  return actions;
}

bool QtMenuItem::SelectByHotkey(const QKeySequence& pressed_hotkey) const {
  if (action() && !action()->isEnabled()) {
    return false;
  }

  if (action_ && !hotkey_.empty() &&
      QKeySequence(QString::fromStdString(hotkey_)) == pressed_hotkey) {
    action_->trigger();
    return true;
  }

  return std::ranges::any_of(
      children_, [&pressed_hotkey](const MenuItemPtr& child_item) {
        return static_cast<const QtMenuItem*>(child_item.get())
            ->SelectByHotkey(pressed_hotkey);
      });
}

void QtMenuItem::OnChildAdded(MenuItem* child_item) {
  QAction* child_action = static_cast<const QtMenuItem*>(child_item)->action();

  if (child_item->is_toggle()) {
    child_action->setCheckable(true);
  }

  if (menu_ && child_action) {
    menu_->addAction(child_action);
  }
}

void QtMenuItem::UpdateToggles() {
  for (const MenuItemPtr& child_item : children_) {
    if (child_item->is_toggle()) {
      QAction* child_action =
          static_cast<const QtMenuItem*>(child_item.get())->action();
      child_action->setChecked(child_item->is_checked());
      child_action->setEnabled(child_item->is_available());
    }
  }
}

}  // namespace ui
}  // namespace xe
