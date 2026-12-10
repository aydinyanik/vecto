#pragma once
#include "collapsible_attribute_section.hpp"
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "lens_flare_element_controls.hpp"
#include "lens_flare_occlusion_controls.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class QComboBox;

namespace vecto::ui {
class ScrubbableDoubleSpinBox;
}

namespace vecto::ui::windows {
class MenuButton;
class LensFlarePresetGallery;

// Lens Flare FX inspector: the starter look chip (with Variations and Edit Lens…),
// Strength, Light Source, Look macros, the Elements list with the selected element's
// attributes, and Output. Every authored value binds keys, Auto Key, reset and mixed
// selections; Fields only occlude the light (the Occlusion section). The Lens
// Designer hosts the same class in Designer mode: only the element stack (groups)
// and the selected element's or group's attributes, through the same commands.
class LensFlareEffectControls final : public QWidget {
 public:
  enum class Mode { inspector, designer };
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  LensFlareEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr,
      Mode mode = Mode::inspector);
  ~LensFlareEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
  // Selects the element (the canvas ghost markers call this); false when absent.
  bool selectElement(const core::Uuid& element);
  // Opens the Lens Designer on the first selected FX (Edit Lens…, double-click).
  void editLens();
  // The Lens Designer library: a new element of `kind` through the element list (a
  // Textured element of the library texture `texture`).
  void addElement(core::LensFlareElementKind kind, std::int32_t texture = 0);
  // The preset gallery under the Look chip (LF-3).
  void openPresets();
  // Save as Preset… for the first selected FX (inspector and Lens Designer).
  std::string savePreset();

 private:
  using S = core::LensFlareSettings;
  using P = core::LensFlarePatch;
  using Entries = std::vector<LensFlareTarget>;
  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  QWidget* row(const QString& label, QWidget* field);
  QWidget* number(std::string_view id);
  QWidget* pair(std::string_view first, std::string_view second);
  QWidget* look_chip();
  QWidget* light_object();
  QWidget* dirt_image();
  QWidget* surface_variation();
  QWidget* light_color();
  QWidget* toggle(const char* label, const char* property, bool S::*member, std::optional<bool> P::*edit);
  // Whether the FX's Light Object gives population lights (LF-4a).
  [[nodiscard]] bool shows_lights(const LensFlareTarget&) const;
  template <class T, std::size_t N>
  QWidget* combo(const char* label, const char* property, T S::*member, std::optional<T> P::*edit,
                 const std::array<std::string_view, N>& choices);
  void vary_look();
  static core::EffectProperties patch(const P&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
  void commit();
  void cancel();
  void preview_color(core::Color, bool rgb_only = false);
  void release_stale_gesture();
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();

  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  std::uint32_t variation_seed_{};
  // Variations of a custom element list: the values before the first take and the
  // last take, per FX (view state, never saved).
  struct VariationBase final {
    core::LensFlareLookValues base, take;
  };
  std::map<std::string, VariationBase> variation_bases_;
  static core::LensFlarePatch look_macros(const core::LensFlareSettings&);
  static bool shows_take(const core::LensFlareSettings&, const core::LensFlareLookValues&);
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] {
        gesture_start_.clear();
        picker_sample_.clear();
      }};
  std::vector<std::function<void(const Entries&)>> updates_;
  // Rows shown only where their property acts (Point vs Object light).
  std::vector<std::pair<QWidget*, std::string>> visibility_;
  MenuButton* look_{};
  CollapsibleAttributeSection* lights_{};
  LensFlarePresetGallery* gallery_{};
  CompactAppearanceColorControl* light_color_{};
  LensFlareElementControls* elements_{};
  std::unique_ptr<LensFlareOcclusionControls> occlusion_;
};
} // namespace vecto::ui::windows
