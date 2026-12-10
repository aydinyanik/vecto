#pragma once
#include "component_animation_controls.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "vecto/core/refine_matte.hpp"
#include <QtWidgets/QVBoxLayout>

namespace vecto::ui::windows {
// Refine Matte: Keep/Remove hint pickers (spatial Fields or drawn objects),
// Hints with Scribbles' segmentation status (and the optional AI model's
// install), the numeric rows and View.
class RefineMatteEffectControls final : public QWidget {
 public:
  using SelectionProvider = std::function<std::vector<core::EffectSelection>(core::EffectType)>;
  RefineMatteEffectControls(core::EditorServices&, SelectionProvider, std::function<void()> changed,
      std::function<void()> previewed, std::function<void(QString)> failed, QWidget* parent = nullptr);
  ~RefineMatteEffectControls() override;
  bool gestureActive() const;
  void setEffect(const core::EffectEntry*);
 private:
  struct Target {
    core::EffectSelection selection; core::RefineMatteSettings settings;
    std::optional<core::Uuid> keep, remove;
  };
  using Entries = std::vector<Target>;
  Entries targets() const;
  std::vector<core::AnimationPropertyAddress> addresses(std::string_view) const;
  template <class T, std::size_t N>
  void add_choice(const char* caption, const char* name, const std::array<std::string_view, N>& labels,
      T core::RefineMatteSettings::* member, std::optional<T> core::RefineMattePatch::* edit, const char* tip);
  void add_picker(bool keep, const char* tip);
  void add_segmentation_status();
  void bind(QWidget*, const std::string& property);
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
