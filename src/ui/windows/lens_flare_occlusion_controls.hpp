#pragma once
#include "component_animation_controls.hpp"
#include "lens_flare_element_controls.hpp"
#include "object_reference_picker.hpp"
#include <QtCore/QPointer>
#include <functional>
#include <utility>
#include <vector>

class QLabel;
class QToolButton;
class QVBoxLayout;
class QWidget;

namespace vecto::ui::windows {
// The Lens Flare Occlusion section: what stands between the light and the camera.
// Field occluders are the FX's own Field layers (their count, Add Field through the
// shared Field creation catalog, Show in the shared Fields list); Mask-object
// occluders are one shared object reference picker per slot (sampler, drop, Step
// keys at lens_flare.occluder.<slot>) with a remove button each, plus an empty
// picker that adds an occluder to every selected FX. Rows show the first selected
// FX's slots; Add and Remove act on the whole selection. Not a widget: it builds
// shared controls into `widget()` and rebuilds the rows when the slots change.
class LensFlareOcclusionControls final {
 public:
  struct Host final {
    std::function<std::vector<LensFlareTarget>()> targets;
    std::function<void(const core::EffectProperties&)> apply;
    std::function<void()> changed;
    std::function<void(QString)> failed;
  };
  LensFlareOcclusionControls(core::EditorServices&, Host, QWidget* parent);
  [[nodiscard]] QWidget* widget() const noexcept { return root_; }
  void refresh(const std::vector<LensFlareTarget>&);

 private:
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> slot_addresses(const core::Uuid& slot) const;
  void build_fields_row();
  void rebuild_rows(const std::vector<LensFlareTarget>&);
  void add_field(core::FieldKind);
  void show_fields();

  core::EditorServices& editor_;
  Host host_;
  QWidget* root_{};
  QLabel* field_summary_{};
  QToolButton* show_fields_{};
  QVBoxLayout* rows_layout_{};
  QPointer<QWidget> rows_;
  AuthoredControlBindings bindings_;
  std::vector<core::LensFlareOccluder> shown_;
  std::vector<std::pair<core::Uuid, QPointer<ObjectReferencePicker>>> pickers_;
};
} // namespace vecto::ui::windows
