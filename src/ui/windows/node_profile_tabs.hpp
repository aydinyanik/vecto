#pragma once
#include "component_animation_controls.hpp"
#include "inspector_refresh.hpp"
#include "spline_profile_editor.hpp"
#include "vecto/core/node_profile_animation.hpp"
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QVBoxLayout>
#include <array>
#include <unordered_map>

namespace vecto::ui::windows {
class NodeProfileTabs final : public QTabWidget {
 public:
  struct Profile final { std::string name; QString label, tooltip; QWidget* controls{}; };
  NodeProfileTabs(core::EditorServices& editor, std::vector<Profile> profiles, QString object_name,
      std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent,
      std::function<void()> preview = {});

  void refresh();

 private:
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  std::vector<Profile> profiles_;
  std::vector<QWidget*> pages_;
  InspectorRefresh refresh_;
  std::vector<core::Uuid> targets_;
  std::unordered_map<std::string, std::vector<core::Uuid>> selections_;
  AuthoredControlBindings keys_;
};
} // namespace vecto::ui::windows
