#pragma once

#include "vecto/core/editor_services.hpp"
#include "edit_gesture.hpp"
#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

#include <functional>
#include <string_view>
#include <vector>

class QFormLayout;
class QLabel;
class QToolButton;
class QVBoxLayout;

namespace vecto::ui::windows {

class NodeProfileTabs;
class ParticleLifeGradientControls;

// One 3D particle inspector page through the shared property rows, laid out as titled
// groups with paired related values (particles-3d.md 4.1): the Emitter shape and
// emission (Object tab), Particle appearance (Emitters and overriding Groups), the
// System Render settings or a Collide operator (Object tab). Rows not used by the
// displayed Shape, Shutter or Response are hidden. Operator pages (Conditions too) open with
// an Applies When line naming the enclosing Conditions, each a link selecting it, and a
// + Condition button that wraps the selected operators in a new Condition (4.3).
class ParticleSectionControls final : public QWidget {
 public:
  enum class Section { emitter, appearance, render, collide, speed, kill, spin, align, follow, sprite, trail, repel, flock, condition,
      change_group, grid_flow, avoid, connect, kaleidoscope, surface_follow, form };
  ParticleSectionControls(core::EditorServices& editor, Section section, std::function<void()> changed,
                          std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent = nullptr);
  void refresh();

 private:
  void rebuild();
  void apply_modes();
  void apply_material_override(const core::Document&);
  void show_row(std::string_view id, bool visible);
  void refresh_applies();
  // The Property of the selected Conditions (its index), -1 when they differ: the unit of
  // Value, Value 2 and Tolerance.
  [[nodiscard]] int condition_unit() const;
  [[nodiscard]] const core::PropertyDefinition* condition_definition(std::string_view id) const;

  core::EditorServices& editor_;
  Section section_;
  std::vector<std::string_view> ids_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  NodeProfileTabs* profiles_{};
  ParticleLifeGradientControls* gradient_{};
  QVBoxLayout* groups_{};
  QLabel* applies_{};
  QToolButton* add_condition_{};
  int condition_unit_{-2};
  // Rows of the current build: the property's widget, its form row and form. Rebuilt
  // widgets are deleted later, so lookups never search by object name.
  struct Entry final { std::string_view id; QWidget* widget{}; QWidget* row{}; QFormLayout* form{}; };
  std::vector<Entry> entries_;
  InspectorRefresh refresh_;
  // The color picker reads its own state after commit returns, and the changed
  // callback can rebuild this page: defer it.
  EditGesture edit_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        QTimer::singleShot(0, this, [this] { changed_(); });
      }};
  InspectorRowFactory rows_;
};

}  // namespace vecto::ui::windows
