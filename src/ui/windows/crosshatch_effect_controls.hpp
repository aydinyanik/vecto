#pragma once
#include "compact_appearance_color_control.hpp"
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/application/color_exposure.hpp"
#include "vecto/core/crosshatch.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
class CrosshatchEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  CrosshatchEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~CrosshatchEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target { core::EffectSelection selection; core::CrosshatchSettings settings; };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  void apply_discrete(const core::CrosshatchPatch&);
  template <class T, std::size_t N>
  void add_choice(const char*, const char*, const std::array<std::string_view,N>&,
      T core::CrosshatchSettings::*, std::optional<T> core::CrosshatchPatch::*, const char*);
  void add_ink_color();
  bool begin_color();
  void preview_color(core::Color, bool rgb_only = false);
  void refresh_color();
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  CompactAppearanceColorControl* ink_custom_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  application::ColorExposureSession picker_sample_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); },
      [this] { gesture_start_.clear(); picker_sample_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  // Rows only one Mode uses; a mixed selection shows both sets.
  std::vector<QWidget*> hatch_widgets_, paint_widgets_;
};
} // namespace vecto::ui::windows
