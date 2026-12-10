#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/animation_key_tools.hpp"
#include <QtWidgets/QWidget>
#include <functional>
#include <cstdint>
#include <optional>
#include <vector>

class QPushButton;
namespace vecto::ui::windows {
class CurveKeyToolRail final : public QWidget {
 public:
  CurveKeyToolRail(core::EditorServices&, std::function<void(const core::ActionResult&)>, QWidget* parent);
  void refresh();
 private:
  core::EditorServices& editor_; // Borrowed from the owning desktop.
  std::vector<std::pair<core::AnimationKeyTool, QPushButton*>> buttons_;
  std::vector<core::TrackKeyRef> selection_;
  std::optional<std::uint64_t> revision_;
  bool transaction_{};
};
} // namespace vecto::ui::windows
