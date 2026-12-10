#pragma once

#include "ui_theme_store.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <optional>

class QCheckBox;
class QComboBox;
class QDialog;
class QLineEdit;
class QListWidget;
class QPushButton;
class QUndoStack;

namespace vecto::ui { class ScrubbableDoubleSpinBox; }
namespace vecto::ui::windows {
class ColorPickerPopover;
class ThemePreview;

class ThemeSettingsPage final : public QWidget {
 public:
  explicit ThemeSettingsPage(QWidget* parent = nullptr);
  ~ThemeSettingsPage() override;

 private:
  void refresh();
  void refresh_color();
  void refresh_preview();
  void select_theme();
  void make_editable();
  void restore(const CustomUiTheme& value);
  void change(const QString& label, const std::function<void(CustomUiTheme&)>& edit);
  void begin_color_edit();
  void preview_color(QColor color);
  void finish_color_edit();
  void preview_rounding(int percent);
  void cancel_color_edit();
  void push_edit(const CustomUiTheme& before, const QString& label);
  bool persist();
  void apply_theme();
  void rename_theme();
  void duplicate_theme();
  void delete_theme();
  void import_theme();
  void export_theme();
  void open_picker();
  void select_role(int index);
  QString unique_name(QString name) const;

  QList<CustomUiTheme> saved_;
  CustomUiTheme value_;
  QList<CustomUiTheme> drafts_;
  std::optional<CustomUiTheme> color_start_;
  bool rounding_pending_{};
  bool builtin_{true};
  bool refreshing_{};
  int role_{};
  QUndoStack* history_{};
  QComboBox* presets_{};
  QPushButton* apply_{};
  QPushButton* rename_{};
  QPushButton* delete_{};
  QPushButton* undo_{};
  QPushButton* redo_{};
  QCheckBox* borderless_{};
  ScrubbableDoubleSpinBox* rounding_{};
  QListWidget* roles_{};
  QPushButton* swatch_{};
  QLineEdit* hex_{};
  std::array<ScrubbableDoubleSpinBox*, 3> rgb_{};
  ThemePreview* preview_{};
  ColorPickerPopover* picker_{};
  QDialog* rename_popup_{};
  QLineEdit* rename_name_{};
};
}  // namespace vecto::ui::windows
