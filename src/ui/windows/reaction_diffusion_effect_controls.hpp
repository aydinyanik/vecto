#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/reaction_diffusion.hpp"
#include <QtWidgets/QVBoxLayout>

class QHBoxLayout;
class QLabel;
class QPushButton;

namespace vecto::ui::windows {
class ReactionDiffusionPatternMap;

class ReactionDiffusionEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  ReactionDiffusionEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~ReactionDiffusionEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);

 private:
  struct Target {
    core::EffectSelection selection;
    core::ReactionDiffusionSettings settings;
  };
  using Entries = std::vector<Target>;
  using Applies = std::function<bool(const core::ReactionDiffusionSettings&)>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  void bind(QWidget*, const std::string& property);
  bool begin_gesture(const char* label);
  void preview(const core::ReactionDiffusionPatch&);
  void apply_discrete(const core::ReactionDiffusionPatch&);
  QWidget* add_numeric(const core::ReactionDiffusionParameter&);
  QWidget* add_pattern_map();
  template <class T, std::size_t N>
  QWidget* add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
      T core::ReactionDiffusionSettings::* member, std::optional<T> core::ReactionDiffusionPatch::* edit,
      QHBoxLayout** layout = nullptr);
  QWidget* add_seed_row();
  QWidget* add_live_row();
  void freeze();
  // Shows `row` only when it applies to every selected effect.
  void when(QWidget* row, Applies applies);
  void finish(const core::ActionResult&);
  void refresh_values();
  void refresh();

  core::EditorServices& editor_;
  SelectionProvider selected_;
  std::function<void()> changed_, previewed_;
  std::function<void(QString)> failed_;
  QVBoxLayout* layout_{};
  ReactionDiffusionPatternMap* map_{};
  QPushButton* pause_{};
  QLabel* status_{};
  AuthoredControlBindings bindings_;
  InspectorRefresh refresh_;
  bool active_{}, refreshing_{}, destroying_{};
  Entries gesture_start_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) { finish(result); }, [this] { gesture_start_.clear(); }};
  std::vector<std::function<void(const Entries&)>> updates_;
  std::vector<std::pair<QWidget*, Applies>> visibility_;
};
} // namespace vecto::ui::windows
