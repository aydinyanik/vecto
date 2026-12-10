#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/flood_fill_fx.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <functional>
#include <span>
#include <vector>

namespace vecto::ui::windows {
// Flood Fill (FX > Texture): Islands, Source Channel, Threshold, Color Tolerance,
// Minimum Area, Output, Angle, Angle Variation and Seed for every selected Flood Fill
// FX (mixed values show as mixed). Rows a mode does not use hide while no selected
// filter uses them.
class FloodFillEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  FloodFillEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~FloodFillEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  using S = core::FloodFillSettings;
  using P = core::FloodFillPatch;
  struct Target {
    core::EffectSelection selection;
    S settings;
  };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  QWidget* row(const QString& label, QWidget* field);
  QWidget* number(const core::FloodFillParameter&, double display_scale, const QString& suffix, int decimals);
  QWidget* seed();
  template <class T>
  QWidget* combo(const QString& label, const char* property, T S::*member, std::optional<T> P::*edit,
                 std::span<const std::string_view> choices);
  // Shows `row` while any selected filter uses `property`.
  void show_when_used(QWidget* row, std::string_view property);
  static core::EffectProperties patch(const P&);
  bool begin();
  bool stream(const core::EffectProperties&);
  void apply(const core::EffectProperties&);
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
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
};
} // namespace vecto::ui::windows
