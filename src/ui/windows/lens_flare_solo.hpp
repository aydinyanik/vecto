#pragma once
#include "vecto/core/lens_flare.hpp"
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
// Solo (LF-2b): a transient view state of the Lens Designer preview, per Lens Flare
// FX — the soloed element and group IDs. It is never authored, saved, keyed or
// rendered into the document's output: only the designer preview reads it. While
// anything of an FX is soloed, the preview shows only soloed elements and the
// members of soloed groups.
class LensFlareSolo final {
 public:
  static LensFlareSolo& instance();
  [[nodiscard]] bool soloed(const core::Uuid& effect, const core::Uuid& component) const;
  [[nodiscard]] bool any(const core::Uuid& effect) const;
  void toggle(const core::Uuid& effect, const core::Uuid& component);
  // Solo Selected: only `component` (none clears the FX's solo).
  void solo_only(const core::Uuid& effect, const std::optional<core::Uuid>& component);
  // A copy of `settings` with every element hidden by solo turned off; unchanged
  // when nothing of the FX is soloed.
  [[nodiscard]] core::LensFlareSettings apply(const core::Uuid& effect, core::LensFlareSettings settings) const;
  // `changed` runs after every solo change while `owner` lives.
  void listen(QObject* owner, std::function<void()> changed);

 private:
  void notify();
  std::map<std::string, std::set<std::string>> soloed_;
  std::vector<std::pair<QPointer<QObject>, std::function<void()>>> listeners_;
};
} // namespace vecto::ui::windows
