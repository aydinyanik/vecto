#pragma once
#include "point_identity_controls.hpp"
#include "vecto/core/property_commands.hpp"
#include "point_source_display_controls.hpp"

#include "product_canvas.hpp"
#include "compact_appearance_color_control.hpp"
#include "property_reset.hpp"
#include "edit_gesture.hpp"
#include "../numeric_field_factory.hpp"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>

namespace vecto::ui::windows {

class PointCloudControls final : public QWidget {
 public:
  void set_preview(std::function<void()> callback);
  PointCloudControls(core::EditorServices& editor, ProductCanvas& canvas,
                     std::function<void()> changed,
                     std::function<void(QString)> failed,
                     QWidget* parent = nullptr);

  void refresh();

  void refresh_brush();

 private:
  void edit_brush_mode(core::PointCloudBrushMode value);
  using BrushSetter = std::function<void(core::PointCloudBrushSettings&, double)>;
  vecto::ui::NumericField* numeric(QString label, double initial, double minimum,
                                   double maximum, double step,
                                   BrushSetter setter);
  static void set_value(vecto::ui::NumericField* field, double value);
  [[nodiscard]] const core::PointCloudIntent* selected_cloud() const;
  template <class Update> void update_cloud(Update update) {
    const auto* source = selected_cloud(); if (!source) return;
    auto replacement = *source; update(replacement);
    const auto replacement_id = replacement.id;
    const auto result = editor_.properties.stream_point_cloud(replacement_id, std::move(replacement));
    // Inside the gesture a failed stream cancels it, then reports.
    if (display_edit_) { if (!display_edit_.check(result)) return; }
    else if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    if (preview_) preview_();
    else { canvas_.submit_scene(); changed_(); }
  }

  core::EditorServices& editor_; ProductCanvas& canvas_;
  std::function<void()> changed_, preview_; std::function<void(QString)> failed_;
  QLabel* heading_{};
  QLabel* values_title_{};
  std::array<QPushButton*, 8> mode_buttons_{};
  vecto::ui::NumericField *radius_{}, *density_{}, *spacing_{}, *strength_{},
      *flow_{}, *randomness_{}, *rotation_{}, *value_{}, *value_randomness_{};
  PointSourceDisplayControls* display_{};
  QCheckBox* orient_to_stroke_{};
  QPushButton* clear_{};
  PointIdentityControls* point_ids_{};
  bool refreshing_{};
  EditGesture display_edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
};

}  // namespace vecto::ui::windows
