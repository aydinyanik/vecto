#include "lens_flare_solo.hpp"

#include <algorithm>

namespace vecto::ui::windows {
LensFlareSolo& LensFlareSolo::instance() {
  static LensFlareSolo solo;
  return solo;
}

bool LensFlareSolo::soloed(const core::Uuid& effect, const core::Uuid& component) const {
  const auto found = soloed_.find(std::string(effect.text()));
  return found != soloed_.end() && found->second.contains(std::string(component.text()));
}

bool LensFlareSolo::any(const core::Uuid& effect) const {
  const auto found = soloed_.find(std::string(effect.text()));
  return found != soloed_.end() && !found->second.empty();
}

void LensFlareSolo::toggle(const core::Uuid& effect, const core::Uuid& component) {
  auto& set = soloed_[std::string(effect.text())];
  const std::string id(component.text());
  if (!set.erase(id)) set.insert(id);
  notify();
}

void LensFlareSolo::solo_only(const core::Uuid& effect, const std::optional<core::Uuid>& component) {
  auto& set = soloed_[std::string(effect.text())];
  set.clear();
  if (component) set.insert(std::string(component->text()));
  notify();
}

core::LensFlareSettings LensFlareSolo::apply(const core::Uuid& effect, core::LensFlareSettings settings) const {
  if (!any(effect)) return settings;
  for (auto& element : settings.elements) {
    const bool shown = soloed(effect, element.id) || (element.group && soloed(effect, *element.group));
    if (!shown) element.enabled = false;
  }
  return settings;
}

void LensFlareSolo::listen(QObject* owner, std::function<void()> changed) {
  listeners_.emplace_back(owner, std::move(changed));
}

void LensFlareSolo::notify() {
  std::erase_if(listeners_, [](const auto& listener) { return listener.first.isNull(); });
  // A listener may rebuild widgets that add listeners: iterate a copy.
  const auto listeners = listeners_;
  for (const auto& [owner, changed] : listeners)
    if (owner) changed();
}
} // namespace vecto::ui::windows
