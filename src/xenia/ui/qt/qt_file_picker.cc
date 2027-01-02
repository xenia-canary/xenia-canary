/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Xenia Canary. All rights reserved.                          *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/ui/qt/qt_file_picker.h"

#include <QFileDialog>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "xenia/base/filesystem.h"
#include "xenia/base/utf8.h"
#include "xenia/ui/qt/qt_window.h"

namespace xe {
namespace ui {

// GTK's file dialog is case-sensitive, so *.png becomes *.[pP][nN][gG].
static std::string MakeCaseInsensitive(const std::string_view patterns) {
  const std::string lower = utf8::lower_ascii(patterns);
  const std::string upper = utf8::upper_ascii(patterns);
  std::string result;

  for (size_t i = 0; i < lower.size(); ++i) {
    if (lower[i] == upper[i]) {
      result += lower[i];
    } else {
      result += {'[', lower[i], upper[i], ']'};
    }
  }

  return result;
}

static QString GetNameFilter(const std::string& name,
                             const std::string& extensions) {
  QStringList patterns = QString::fromStdString(MakeCaseInsensitive(extensions))
                             .split(';', Qt::SkipEmptyParts);

  // *.* only matches names with a dot outside Windows.
  patterns.replaceInStrings("*.*", "*");

  QString label = QString::fromStdString(name);
  const qsizetype patterns_start = label.indexOf(" (");

  if (patterns_start > 0) {
    label.truncate(patterns_start);
  }

  return label + " (" + patterns.join(' ') + ")";
}

bool QtFilePicker::Show(Window* parent_window) {
  QFileDialog dialog(
      parent_window ? static_cast<QtWindow*>(parent_window)->widget() : nullptr,
      QString::fromStdString(title()));

  dialog.setAcceptMode(mode() == Mode::kSave ? QFileDialog::AcceptSave
                                             : QFileDialog::AcceptOpen);

  if (type() == Type::kDirectory) {
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly);
  } else {
    if (mode() == Mode::kSave) {
      dialog.setFileMode(QFileDialog::AnyFile);
    } else {
      dialog.setFileMode(multi_selection() ? QFileDialog::ExistingFiles
                                           : QFileDialog::ExistingFile);
    }

    QStringList name_filters;

    for (const auto& [name, extensions] : extensions()) {
      name_filters.append(GetNameFilter(name, extensions));
    }

    dialog.setOption(QFileDialog::HideNameFilterDetails);
    dialog.setNameFilters(name_filters);
    dialog.setDefaultSuffix(QString::fromStdString(default_extension()));
  }

  if (!initial_directory().empty()) {
    dialog.setDirectory(
        QString::fromStdU16String(initial_directory().u16string()));
  }

  if (!file_name().empty()) {
    dialog.selectFile(QString::fromStdString(file_name()));
  }

  if (dialog.exec() != QDialog::Accepted) {
    return false;
  }

  std::vector<std::filesystem::path> paths;

  for (const QString& path : dialog.selectedFiles()) {
    paths.push_back(xe::to_path(path.toStdU16String()));
  }

  set_selected_files(std::move(paths));

  return true;
}

}  // namespace ui
}  // namespace xe
