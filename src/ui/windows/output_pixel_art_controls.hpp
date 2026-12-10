#pragma once

#include "vecto/core/output_intent.hpp"
#include <QtCore/QString>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QVBoxLayout;
class QWidget;

namespace vecto::ui { class ScrubbableDoubleSpinBox; }

namespace vecto::ui::windows {

// Pixel-art and game-asset output of the render configuration: Pixel Snap,
// Anti-aliasing and Upscale (OUTPUT-005) and PNG sprite sheets (OUTPUT-006).
// Output-preset state like the PDF and AV1 controls: Apply/Revert, history and named
// presets carry it; none of it is keyable.
class OutputPixelArtControls final {
 public:
  // Receives the preset with this component's fields updated; other fields unchanged.
  using Changed = std::function<void(const core::RasterExportPreset&)>;
  OutputPixelArtControls(QWidget* parent, QVBoxLayout* rows, Changed changed,
                         std::function<void()> committed, std::function<void()> cancelled);

  // `rendered_*` is the size before Upscale; the readout adds the delivered size.
  void set_value(const core::RasterExportPreset& preset, std::uint32_t rendered_width,
                 std::uint32_t rendered_height);
  void setEnabled(bool enabled);

 private:
  [[nodiscard]] ui::ScrubbableDoubleSpinBox* whole_field(const char* name, const QString& label, double maximum,
                                                         const QString& suffix);
  void refresh_enabled();
  void emit_changed();

  QWidget* pane_{};
  QComboBox* snap_{};
  QCheckBox* antialiasing_{};
  ui::ScrubbableDoubleSpinBox* upscale_{};
  QLabel* delivered_{};
  QCheckBox* sprite_sheet_{};
  ui::ScrubbableDoubleSpinBox* sprite_columns_{};
  ui::ScrubbableDoubleSpinBox* sprite_padding_{};
  core::RasterExportPreset value_;
  bool enabled_{true};
  Changed changed_;
  std::function<void()> committed_;
};

}  // namespace vecto::ui::windows
