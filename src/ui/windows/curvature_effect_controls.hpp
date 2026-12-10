#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/curvature_fx.hpp"
#include "vecto/core/effect_animation.hpp"
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>
#include <functional>
#include <span>
#include <vector>

namespace vecto::ui::windows {
// Curvature (FX > Texture): Input, Source Channel or Normal Type, Depth, Radius, Output
// and Intensity for every selected Curvature FX (mixed values show as mixed). Rows that
// do not apply to the selected Input hide.
class CurvatureEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  CurvatureEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~CurvatureEffectControls() override;
  [[nodiscard]] bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  using S = core::CurvatureFxSettings;
  using P = core::CurvatureFxPatch;
  struct Target {
    core::EffectSelection selection;
    S settings;
  };
  using Entries = std::vector<Target>;
  [[nodiscard]] Entries targets() const;
  [[nodiscard]] std::vector<core::AnimationPropertyAddress> addresses(std::string_view property) const;
  void bind(QWidget*, const std::string& property);
  QWidget* row(const QString& label, QWidget* field);
  QWidget* number(const core::CurvatureFxParameter&, double display_scale, const QString& suffix, int decimals);
  template <class T>
  QWidget* combo(const QString& label, const char* property, T S::*member, std::optional<T> P::*edit,
                 std::span<const std::string_view> choices);
  void show_for_input(QWidget*, core::CurvatureFxInput);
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
