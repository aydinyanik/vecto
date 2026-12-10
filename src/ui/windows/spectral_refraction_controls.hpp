#pragma once

#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/spectral_refraction.hpp"
#include <QtWidgets/QWidget>

class QBoxLayout;
class QComboBox;
class QPushButton;
class QVBoxLayout;
namespace vecto::ui::windows {
// The same authored controls serve Attributes and the active-light quick bar.
class SpectralRefractionControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  SpectralRefractionControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr,
      bool compact = false);
  ~SpectralRefractionControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  using S = core::SpectralRefractionSettings;
  using P = core::SpectralRefractionPatch;
  using L = core::SpectralLight;
  using LP = core::SpectralLightPatch;
  struct Target { core::EffectSelection selection; S settings; std::optional<std::size_t> light; bool editable{}; };
  using Entries = std::vector<Target>;
  Entries targets(bool light_only = false) const;
  static bool editable(const Entries&, bool light_only = false);
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view field, bool light) const;
  void bind(QWidget*, std::string field, bool light);
  QWidget* number(const char* label, const char* field, double S::*, std::optional<double> P::*, double step);
  QWidget* light_number(const char* label, const char* field, double L::*, std::optional<double> LP::*, double step);
  QWidget* light_toggle(const char* label, const char* field, bool L::*, std::optional<bool> LP::*);
  QComboBox* light_selector(QWidget*);
  void setup_lights(QVBoxLayout*);
  QWidget* mode_control();
  void setup_color();
  bool can_bind_light(const Entries&) const;
  void bind_light_to_null();
  void change_light(int index);
  void edit_lights(bool add);
  LP light_patch() const;
  void release_stale_gesture();
  bool begin(bool light);
  bool stream(const P&);
  void apply(const P&);
  void preview_color(core::Color, bool rgb_only = false);
  void finish(const core::ActionResult&);
  void refresh();
  void refresh_values();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QBoxLayout* layout_{};
  QComboBox* lights_{};
  QPushButton* add_{};
  QPushButton* remove_{};
  QPushButton* bind_null_{};
  CompactAppearanceColorControl* color_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  application::ColorExposureSession picker_sample_;
  Entries gesture_start_;
  bool active_{}, refreshing_{}, destroying_{};
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); },
      [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
}
