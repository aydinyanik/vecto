#include "spectral_light_selection.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/effect_animation.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtWidgets/QWidget>
#include <algorithm>
#include <cstdint>
#include <unordered_map>

namespace vecto::ui::windows {
namespace {
class LightSelection final : public QObject {
 public:
  explicit LightSelection(QObject* parent) : QObject(parent) { setObjectName("SpectralLightSelection"); }
  const core::EditorServices* editor{};
  std::uint64_t session{};
  std::unordered_map<std::string, core::Uuid> lights;
};
LightSelection& state(const QWidget& widget, const core::EditorServices& editor) {
  // Floating docks are windows too, but retain their owning main-window parent.
  auto* root = const_cast<QWidget*>(&widget);
  while (root->parentWidget()) root = root->parentWidget();
  LightSelection* found = nullptr;
  for (auto* child : root->children())
    if (auto* selection = dynamic_cast<LightSelection*>(child)) { found = selection; break; }
  if (!found) found = new LightSelection(root);
  const auto session = editor.session.document_session_generation();
  if (found->editor != &editor || found->session != session) {
    found->editor = &editor; found->session = session; found->lights.clear();
  }
  return *found;
}
}
std::optional<std::size_t> spectral_light_index(const QWidget& widget,
    const core::EditorServices& editor, const core::EffectEntry& effect) {
  const auto& lights = effect.spectral_refraction.lights;
  if (lights.empty()) return std::nullopt;
  auto& selection = state(widget, editor);
  const auto selected = selection.lights.find(effect.id.text());
  if (selected != selection.lights.end()) {
    const auto at = std::ranges::find(lights, selected->second, &core::SpectralLight::id);
    if (at != lights.end()) return std::size_t(at - lights.begin());
  }
  return 0;
}
void select_spectral_light(const QWidget& widget, const core::EditorServices& editor,
                          const core::Uuid& effect, const core::Uuid& light) {
  select_effect_component(widget, editor, effect, light);
}
std::optional<core::Uuid> selected_effect_component(const QWidget& widget, const core::EditorServices& editor,
                                                    const core::Uuid& effect) {
  auto& selection = state(widget, editor);
  const auto found = selection.lights.find(std::string(effect.text()));
  if (found == selection.lights.end()) return std::nullopt;
  return found->second;
}
void select_effect_component(const QWidget& widget, const core::EditorServices& editor,
                             const core::Uuid& effect, const core::Uuid& component) {
  state(widget, editor).lights.insert_or_assign(std::string(effect.text()), component);
}
bool spectral_effect_editable(const core::EditorServices& editor, const core::EffectSelection& selection) {
  // IOR exists even for an empty rig. Disabled FX/lights/tracks remain editable;
  // the authoritative property boundary owns locks, including linked definition users.
  return core::animation_component_editable(editor.session.document(),
      {selection.definition, core::effect_animation_property(selection.effect, "spectral_refraction.ior")});
}
}
