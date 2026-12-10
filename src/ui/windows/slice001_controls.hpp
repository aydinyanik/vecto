#pragma once
#include "qr_payload_field.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/transform_prefix.hpp"
#include "vecto/core/layout.hpp"
#include "../numeric_field_factory.hpp"
#include "../field_menu_command.hpp"
#include "component_animation_controls.hpp"
#include "node_profile_tabs.hpp"
#include "mixed_value_widgets.hpp"
#include "ui_icons.hpp"
#include "property_layout.hpp"
#include "collapsible_attribute_section.hpp"
#include "attribute_group_header.hpp"
#include "property_reset.hpp"
#include "point_identity_controls.hpp"
#include "visibility_range_controls.hpp"
#include "object_reference_picker.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonObject>
#include <QtCore/QSettings>
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
class DrawingShowControls;
class GuideRoleControl;  // GAME-034
class DrawOrderControls;  // GAME-035

class RigBoneInfluenceControls;
class LivePaintFillControls;
class DimensionControls;

enum class AttributeTabId : std::uint8_t {
  layout,
  basic,
  object,
  remap,
  transform,
  appearance,
  audio_fx,
  compositing,
  effectors,
  fields,
  physics,
  solid,
  sources,
  child_transforms,
  display,
  output,
  nodes,
  input,
  simulation,
  curve_probes,
  particle_appearance,
  particle_render,
  asset,
  custom,
  mask,
  timing,
  character,
  color,
  layer_3d_export,
};

#include "collapsible_attribute_page.inc"

// Basic is intentionally limited to identity, lifecycle/rendering state, and
// protection. Object-specific parameters and transforms live in other tabs.
class Slice001Controls final : public QScrollArea {
 public:
  Slice001Controls(core::EditorServices& editor, std::function<void()> changed,
                   std::function<void(QString)> failed, QWidget* parent = nullptr);

  void refresh();

 private:
  QCheckBox* lock_check(QString text, core::LockScope scope, QWidget* parent);

  void refresh_lock(QCheckBox* check, core::LockScope scope);

  void rename();

  void finish(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  QLineEdit* rename_{};
  std::vector<core::Uuid> rename_targets_;
  QComboBox* visibility_{};
  QCheckBox* clip_children_{};
  QComboBox* ignore_clip_{};
  QWidget* ignore_clip_row_{};
  QComboBox* precision_{};  // Compositing Precision override; structural, never keyed
  QWidget* precision_row_{};
  AnimationKeyButton *clip_key_{}, *ignore_key_{};
  VisibilityRangeControls* visibility_ranges_{};
  DrawingShowControls* drawing_show_{};  // Drawing Layers
  GuideRoleControl* guide_{};  // GAME-034: the Guide role under Clip children
  DrawOrderControls* draw_order_{};  // GAME-035: parts inside a defined character
  AnimationKeyButton *enabled_key_{}, *visibility_key_{};
  QCheckBox *enabled_{}, *selection_lock_{}, *transform_lock_{},
      *hierarchy_lock_{}, *branch_lock_{};
  bool refreshing_{};
};

class TransformAttributesControls final : public QScrollArea {
 public:
  TransformAttributesControls(core::EditorServices& editor, std::function<void()> changed,
                              std::function<void()> preview,
                              std::function<void(QString)> failed,
                              QWidget* parent = nullptr);

  void refresh(bool position_tangent_preview = false);

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  struct NumberField final {
    std::string id;
    vecto::ui::NumericField* control{};
    AnimationKeyButton* key{};
  };

  void add_number(QVBoxLayout* layout, QString label, std::string_view id,
                  double default_value);
  // Three Coordinates columns at any inspector width (WRAP-A fix MJ1): where the full labels ("Position X") with
  // the graph buttons of graph-driven channels do not fit the viewport, every Coordinates field shows its short
  // label ("P.X"); its help tooltip names it in full.
  void fit_coordinate_labels();
  [[nodiscard]] static QString short_coordinate_label(const QString& full);

  void commit();

  void cancel();

  void finish(const core::ActionResult& result);

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void()> preview_;
  std::function<void(QString)> failed_;
  std::vector<NumberField> fields_;
  QCheckBox* spatial_enabled_{};
  AnimationKeyButton* spatial_key_{};
  QLabel* fixed_{}; // why a Motion Tracker's transform is read-only
  std::size_t coordinate_count_{};
  std::vector<std::pair<QString, QString>> coordinate_labels_; // full, short
  std::size_t coordinate_labels_signature_{};
  std::vector<core::Uuid> animation_feedback_selection_;
  std::int32_t animation_feedback_frame_{};
  bool animation_feedback_ready_{};
  QVBoxLayout* prefix_layout_{};
  bool refreshing_{};
};

#include "slice001_animation_controls.inc"

#include "object_type_properties_panel.inc"
#include "object_properties_panels.inc"

}  // namespace vecto::ui::windows
