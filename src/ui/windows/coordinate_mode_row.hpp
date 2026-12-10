#pragma once
// The Coordinates choice shared by Corner Pin and Envelope (docs/features/motion-tracking.md 8.1-8.3):
// one combo built the same way for both owners, and the Envelope's rows: Coordinates, whose switch
// converts static corners through DeformerCommands::set_envelope_coordinate_mode (keyed or
// graph-driven corners keep their values and the status says so) and whose corner fields Reset to
// the rest of the sampled mode (with the field range of that mode), Interpolation (Bilinear or
// Perspective, an ordinary keyable choice) and, for an Envelope a Surface Pin drives (Pin to
// Surface · Envelope, Follow Surface), Snap to Surface and its one Hold (keyable, mixed-aware).
#include "vecto/core/document_intents.hpp"

#include <QtCore/QString>
#include <QtWidgets/QWidget>

#include <array>
#include <functional>
#include <string_view>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QToolButton;
namespace vecto::core { struct AnimationPropertyAddress; struct EditorServices; struct PropertyDescriptor; }
namespace vecto::ui { class NumericField; }
namespace vecto::ui::windows {
class AnimationKeyButton;

enum class CoordinateModeOwner { corner_pin, envelope };
// The Envelope's corners where the frame draws them: its sampled corners and mode with this
// frame's node-graph writes applied (a surface-pinned or track-linked Envelope's canvas handles sit
// on the written corners, as a pinned Corner Pin's do).
[[nodiscard]] std::array<core::Point, 4> shown_envelope_corners(const core::EditorServices&, const core::BendIntent&);
// The combo of `owner`'s modes (item data = the stored choice name), named after `property`.
[[nodiscard]] QComboBox* coordinate_mode_combo(QWidget* parent, std::string_view property, CoordinateModeOwner owner);
// The Destinations item's text: owner-local coordinates, or the artboard's for a group's Corner Pin.
[[nodiscard]] QString coordinate_destinations_label(bool artboard);

class EnvelopeCoordinateRow final : public QWidget {
 public:
  EnvelopeCoordinateRow(core::EditorServices&, std::function<void()> changed, std::function<void(QString)> failed,
                        QWidget* parent);
  // `corners`: the eight corner fields (TL x .. BL y); their Reset becomes mode-aware here.
  void bind_corners(const std::array<vecto::ui::NumericField*, 8>& corners);
  // The mode and interpolation descriptors of the selection (null: no Envelope selected, the rows hide).
  void refresh(const core::PropertyDescriptor* mode, const core::PropertyDescriptor* interpolation);
  [[nodiscard]] bool refreshing() const noexcept { return refreshing_; }
  [[nodiscard]] QComboBox* combo() const noexcept { return combo_; }
  [[nodiscard]] QComboBox* interpolation() const noexcept { return interpolation_; }

 private:
  void switch_mode(int index);
  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  void set_interpolation(int index);
  void refresh_surface();
  [[nodiscard]] std::vector<core::Uuid> pinned() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> hold_addresses() const;
  QComboBox* combo_{};
  QComboBox* interpolation_{};
  AnimationKeyButton* key_{};
  AnimationKeyButton* interpolation_key_{};
  QWidget* surface_{};
  QToolButton* snap_{};
  QCheckBox* hold_{};
  AnimationKeyButton* hold_key_{};
  std::array<vecto::ui::NumericField*, 8> corners_{};
  bool refreshing_{};
};
}  // namespace vecto::ui::windows
