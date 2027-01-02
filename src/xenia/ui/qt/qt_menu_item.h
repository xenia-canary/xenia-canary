/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_QT_QT_MENU_ITEM_H_
#define XENIA_UI_QT_QT_MENU_ITEM_H_

#include <QAction>
#include <QKeySequence>
#include <QList>
#include <QMenu>

#include <functional>
#include <memory>
#include <string>

#include "xenia/ui/menu_item.h"

namespace xe {
namespace ui {

class QtMenuItem final : public MenuItem {
 public:
  QtMenuItem(Type type, const std::string& text, const std::string& hotkey,
             std::function<void()> callback);

  void SetEnabled(bool enabled) override;

  QList<QAction*> GetChildActions() const;

  bool SelectByHotkey(const QKeySequence& pressed_hotkey) const;

 protected:
  void OnChildAdded(MenuItem* child_item) override;

 private:
  void UpdateToggles();

  QAction* action() const {
    return menu_ ? menu_->menuAction() : action_.get();
  }

  std::unique_ptr<QMenu> menu_;
  std::unique_ptr<QAction> action_;
};

}  // namespace ui
}  // namespace xe

#endif  // XENIA_UI_QT_QT_MENU_ITEM_H_
