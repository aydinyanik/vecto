#pragma once

#include "component_animation_controls.hpp"
#include "vecto/core/point_identity.hpp"
#include "../numeric_field.hpp"
#include "edit_gesture.hpp"

#include <QtWidgets/QComboBox>
#include <QtWidgets/QVBoxLayout>
#include <limits>

namespace vecto::ui::windows {

class PointIdentityControls final : public QWidget {
 public:
  PointIdentityControls(core::EditorServices& editor, std::function<void()> changed,
      std::function<void()> preview, std::function<void(QString)> failed,
      QWidget* parent = nullptr);

  void refresh(bool node_tool_active);

 private:
  struct Row {
    core::Uuid uuid; std::uint32_t id; core::Point position;
    bool operator==(const Row&) const = default;
  };
  void select_point();
  void edit(double value);
  core::EditorServices& editor_;
  std::function<void()> changed_, preview_;
  std::function<void(QString)> failed_;
  QComboBox* picker_{};
  ui::NumericField* id_{};
  std::vector<Row> rows_;
  std::optional<core::Uuid> cached_primary_;
  std::uint64_t revision_{};
  std::uint64_t generation_{};
  std::vector<std::pair<core::Uuid, core::Uuid>> targets_;
  EditGesture gesture_{editor_, [this](QString message) { failed_(std::move(message)); },
      [this](const core::ActionResult& result) {
        if (!result.ok) failed_(QString::fromStdString(result.message));
        changed_();
      }};
};

}  // namespace vecto::ui::windows
