#pragma once

#include "vecto/core/editor_types.hpp"
#include "../numeric_field.hpp"
#include "artboard_background_controls.hpp"
#include "artboard_audio_output_controls.hpp"
#include "artboard_physics_controls.hpp"
#include "artboard_preset_dialog.hpp"
#include "document_cmyk_profile_control.hpp"
#include "document_profile_control.hpp"
#include "document_rendering_space_control.hpp"

#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QWidget>

#include <cmath>
#include <cstdint>
#include <functional>
#include <utility>

namespace vecto::ui::windows {

class ArtboardManagerControls final : public QWidget {
 public:
  ArtboardManagerControls(core::EditorServices& editor, std::function<void()> changed,
                          std::function<void(QString)> failed, QWidget* parent = nullptr);

  ~ArtboardManagerControls() override;

  QWidget* physics_page() const;
  QWidget* color_page() const;

  void refresh();

 private:
  QLabel* category(QString text);

  vecto::ui::ScrubbableDoubleSpinBox* frame(
      QString object_name, QString accessible_name, QString label);

  void apply(const core::ActionResult& result);

  void set_timeline();

  void set_range();

  core::EditorServices& editor_;
  DocumentProfileControl* document_profile_{};
  DocumentCmykProfileControl* document_cmyk_profile_{};
  DocumentRenderingSpaceControl* document_rendering_space_{};
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLabel* title_{};
  ArtboardBackgroundControls* background_{};
  ArtboardPhysicsControls* physics_{};
  ArtboardAudioOutputControls* audio_output_{};
  QScrollArea* physics_page_{};
  QScrollArea* color_page_{};
  ArtboardSettingsFields* fields_{};
  QComboBox* preset_{};
  QComboBox* seamless_{};
  vecto::ui::ScrubbableDoubleSpinBox* grid_columns_{};
  vecto::ui::ScrubbableDoubleSpinBox *start_{}, *end_{}, *fps_{}, *shutter_{};
};

}  // namespace vecto::ui::windows
