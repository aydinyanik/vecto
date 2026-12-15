#pragma once
#include "character_selection_controls.hpp"
#include "vecto/core/text_typography_edit.hpp"
#include "../numeric_field.hpp"
#include "mixed_value_widgets.hpp"
#include "property_reset.hpp"
#include "font_family_popup.hpp"
#include "typography_dropdown.hpp"
#include "typography_weight_control.hpp"
#include "text_font_preferences.hpp"
#include "component_animation_controls.hpp"
#include "reference_path_field.hpp"
#include "ui_theme.hpp"
#include <QtGui/QFontDatabase>
#include <QtWidgets/QGroupBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QWidgetAction>
#include <array>
#include <functional>

namespace vecto::ui::windows {
class Slice002Controls final : public QWidget {
 public:
  static core::FontFaceInfo portable_face_info(const QString& family, const QString& style, const QFont& font);

  Slice002Controls(core::EditorServices& editor, bool compact, std::function<void()> changed,
      std::function<void()> preview_changed, std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();
  std::function<void(std::vector<core::ReferenceUse>, QString)> relink_font_files;

 protected:
  void hideEvent(QHideEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  using Properties = std::vector<core::PropertyDescriptor>;
  static int slant_of(const QString& style);
  static bool bundled_fallback(const core::FontFaceInfo& face);
  void bind(QWidget* field, std::string_view property);
  QWidget* labeled(QString label, QWidget* field);
  QWidget* draw_order_row();
  QWidget* content_field();
  void connect_number(ui::ScrubbableDoubleSpinBox* field, std::string_view property);
  ui::ScrubbableDoubleSpinBox* spin(const core::TextTypographyProperty& spec);

#include "typography_options_controls.inc"

  bool stream(std::string_view id, core::PropertyValue value, bool font = false);
  void apply(std::vector<core::PropertyEdit> edits, const std::string& label);
  bool finish_preview(bool commit);
  bool begin_preview(bool font);
  void open_picker();
  void discover_fonts();
  std::vector<core::ReferenceUse> font_file_uses() const;
  void refresh_font_path();
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_changed_;
  std::function<void(QString)> failed_;
  TypographyFamilyButton* family_{}; FontFamilyPopup* popup_{};
  ReferencePathField* font_path_{};
  TypographyWeightControl* weight_{}; TypographyComboBox* style_{};
  ui::ScrubbableDoubleSpinBox* size_{};
  std::array<QToolButton*,3> alignment_{}; QToolButton* justify_{};
  QString current_family_, font_options_key_;
  AuthoredControlBindings bindings_;
  std::vector<std::function<void(const Properties&)>> refresh_fields_;
  std::vector<std::pair<QWidget*,std::string>> feature_fields_;
  std::vector<QMenu*> flyouts_;
  bool preview_owned_{}, font_preview_active_{}, updating_{};
};
} // namespace vecto::ui::windows
