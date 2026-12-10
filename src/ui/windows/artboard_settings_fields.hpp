#pragma once

#include "../numeric_field.hpp"
#include "property_reset.hpp"
#include "attribute_group_header.hpp"
#include "ui_icons.hpp"
#include "vecto/core/document_intents.hpp"

#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <array>
#include <filesystem>

namespace vecto::ui::windows {

// Artboard Settings › Output › Custom ICC profile…: reads the chosen file into a document resource (RGB or CMYK
// output destinations); throws std::runtime_error with the user-facing reason.
[[nodiscard]] core::IccProfileRef output_icc_resource(const std::filesystem::path& path);

// Shared controls and edit semantics; only the arrangement differs in the picker.
class ArtboardSettingsFields final : public QWidget {
 public:
  enum class Presentation { inspector, preset_dialog, render_settings };

  ArtboardSettingsFields(std::function<void(const core::ArtboardIntent&)> changed,
                        bool margins, QWidget* parent = nullptr,
                        Presentation presentation = Presentation::inspector);

  ~ArtboardSettingsFields() override;

  // Adds a labeled row to the Color section, above the artboard output profile.
  void addColorRow(const QString& label, QWidget* control);

  void addSizePreset(QWidget* control);
  void addBackgroundRow(const QString& label, QWidget* control);
  // Inspector: places a host section between the size rows and Print settings.
  void addAfterDimensions(QWidget* widget);
  // Not shown by the inspector presentation; the host places it (Color tab).
  QWidget* colorSection() const { return color_section_; }

  void setUnitOptions(QWidget* options);

  void refresh(const core::ArtboardIntent& board);

 private:
  QLabel* row_label(const QString& text);
  ScrubbableDoubleSpinBox* number(const char* id, const char* label, double low, double high, double initial);
  QToolButton* orientation(bool landscape);
  void add_edges(QGridLayout* layout, int row, const char* name,
                 std::array<ScrubbableDoubleSpinBox*, 4>& fields, QCheckBox*& link);
  void dimensions(bool width);
  void publish();
  void choose_custom_profile();
  void refresh_custom_profile(const core::IccProfileRef& icc);

  std::function<void(const core::ArtboardIntent&)> changed_;
  Presentation presentation_;
  core::ArtboardIntent draft_;
  bool refreshing_{};
  std::string custom_profile_sha256_;
  QVBoxLayout* layout_{};
  QVBoxLayout *dimensions_rows_{}, *background_rows_{}, *after_dimensions_rows_{};
  QWidget* color_section_{};
  ScrubbableDoubleSpinBox *width_{}, *height_{}, *ppi_{};
  QComboBox *unit_{}, *output_profile_{};
  QVBoxLayout* color_rows_{};
  QAbstractButton* lock_{};
  QToolButton *portrait_{}, *landscape_{};
  QCheckBox *bleed_link_{}, *margin_link_{};
  std::array<ScrubbableDoubleSpinBox*, 4> bleed_{}, margins_{};
};
}  // namespace vecto::ui::windows
