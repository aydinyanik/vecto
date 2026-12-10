#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/color_animation.hpp"
#include <QtCore/QString>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {

// Owns the single continuous transaction shared by popover color samplers.
class AppearanceColorEditSession final {
 public:
  using SelectionProvider = std::function<std::vector<core::AppearanceEntrySelection>()>;
  using Completed = std::function<void(const core::ActionResult&)>;

  AppearanceColorEditSession(core::EditorServices& editor, SelectionProvider selections,
                             Completed completed, std::function<void()> previewed,
                             std::function<void()> canceled,
                             std::function<void(QString)> failed);

  std::vector<core::AnimationPropertyAddress> animationAddresses() const;

  bool begin();

  void preview(core::Color color);

  void commit();

  void cancel();

 private:
  void fail(const core::ActionResult& result);

  core::EditorServices& editor_;
  SelectionProvider selections_;
  Completed completed_;
  std::function<void()> previewed_;
  std::function<void()> canceled_;
  std::function<void(QString)> failed_;
  std::vector<core::AppearanceEntrySelection> entries_;
  std::uint64_t start_revision_{};
  bool changed_{};
};

// The ramp an entry exposes to color editing: a Fill gradient or an enabled Stroke gradient. Sets
// `path` for a Stroke path-length ramp.
[[nodiscard]] const std::vector<core::GradientStop>* ramp_of(const core::AppearanceEntry& entry, bool& path);

}  // namespace vecto::ui::windows
