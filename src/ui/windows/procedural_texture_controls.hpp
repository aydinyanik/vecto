#pragma once

#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/procedural_texture.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {

class ProceduralTextureControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ProceduralTextureControls(core::EffectType, core::EditorServices&, SelectionProvider,
      std::function<void()> changed, std::function<void()> previewed,
      std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~ProceduralTextureControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  struct Target final {
    core::EffectSelection selection;
    core::SlopeBlurSettings slope;
    core::TextureBlendSettings blend;
    std::optional<core::Uuid> source;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  void bind(QWidget*, const std::string& property);
  void apply(const core::EffectProperties&);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();
  QWidget* row(const QString&, QWidget*);
  QWidget* numeric(std::string_view property, std::string_view label, double initial,
      double minimum, double maximum, double display_scale, int decimals,
      std::function<double(const Target&)>, std::function<void(core::EffectProperties&, double)>);
  core::EffectType type_;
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
  std::vector<QWidget*> height_controls_, normal_controls_;
  QWidget* softness_{};
};

} // namespace vecto::ui::windows
