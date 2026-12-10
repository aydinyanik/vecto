#pragma once

#include "artboard_preset_widgets.hpp"
#include "artboard_settings_fields.hpp"
#include "compact_appearance_color_control.hpp"
#include "ui_theme.hpp"
#include "window_header.hpp"

#include <QtCore/QSet>
#include <QtGui/QScreen>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QDialog>
#include "product_dialog.hpp"
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QScrollArea>

namespace vecto::ui::windows {

class ArtboardPresetDialog final : public QDialog {
 public:
  ArtboardPresetDialog(const core::ArtboardIntent& board,
      std::function<bool(const core::ArtboardIntent&, core::ResizeAnchor, bool)> apply,
      QWidget* parent = nullptr);

  ~ArtboardPresetDialog() override;

 private:
  QFrame* divider(Qt::Orientation orientation);
  void add_category(const char* name, const char* category, QStringView symbol);
  QWidget* create_anchors();
  void refresh_details();
  void validate_draft();
  void rebuild_cards();
  void save_custom();

  core::ArtboardIntent draft_;
  core::Color color_before_;
  std::function<bool(const core::ArtboardIntent&, core::ResizeAnchor, bool)> apply_;
  std::vector<ArtboardPreset> presets_;
  QString selected_;
  QSet<QString> collapsed_groups_;
  core::ResizeAnchor anchor_{core::ResizeAnchor::center};
  QLineEdit* search_{};
  QListWidget* categories_{};
  QWidget* cards_{};
  QVBoxLayout* card_layout_{};
  QButtonGroup* card_buttons_{};
  QLabel *preset_name_{}, *error_{};
  ArtboardPresetPreview* preview_{};
  ArtboardSettingsFields* fields_{};
  QCheckBox *use_units_{}, *transparent_{}, *resize_artwork_{};
  CompactAppearanceColorControl* color_{};
  QPushButton* apply_button_{};
};
}  // namespace vecto::ui::windows
