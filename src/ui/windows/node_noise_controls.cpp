#include "node_noise_controls.hpp"
#include "vecto/core/property_commands.hpp"

namespace vecto::ui::windows {

NodeNoiseControls::NodeNoiseControls(core::EditorServices& editor, std::function<void()> changed,
    std::function<void()> preview, std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(preview ? std::move(preview) : changed_), failed_(std::move(failed)) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  hide();
}

// The editor is built for the first selection with noise settings.
void NodeNoiseControls::ensure_control() {
  if (control_) return;
  control_ = new NoiseSettingsControl({
      [this] {
        return gesture_.begin("Noise Settings");
      },
      [this](const core::ScalarNoiseSettings&) {
        if (!gesture_) return;  // a failed stream already ended this gesture
        auto patch = control_->changedProperties();
        // Edge constrains its sampled metric, not the companion's authored keys.
        if (patch.cellular_output) patch.cellular_metric.reset();
        std::vector<core::PropertyEdit> edits;
        const auto value = []<class T>(T member) -> core::PropertyValue {
          if constexpr (std::is_enum_v<T>) return std::string(core::noise_animation_enum_name(member));
          else if constexpr (std::is_same_v<T, bool>) return member;
          else return static_cast<double>(member);
        };
#define NOISE_FIELD(MEMBER, LOW, HIGH) if (patch.MEMBER) edits.push_back({core::node_noise_animation_property(#MEMBER), value(*patch.MEMBER)});
#include "vecto/core/noise_animation_fields.inc"
#undef NOISE_FIELD
        if (gesture_.check(editor_.properties.stream_properties(edits))) preview_();
      },
      [this] { finish(false); }, [this] { finish(true); }}, this);
  bind_noise_animation(*control_, editor_, [this](std::string_view field) {
    const auto property = core::node_noise_animation_property(field);
    std::vector<core::AnimationPropertyAddress> addresses;
    for (const auto& owner : editor_.properties.animation_property_targets(property)) addresses.push_back({owner, property});
    return addresses;
  }, changed_, failed_);
  layout()->addWidget(control_);
}

void NodeNoiseControls::refresh() {
  if (gesture_ && editor_.session.transaction_active()) return;
  gesture_.release();
  auto targets = editor_.properties.animation_property_targets(core::kScalarNoiseFamily);
  if (editor_.session.inspected_selection().primary) {
    const auto primary = std::ranges::find(targets, *editor_.session.inspected_selection().primary);
    if (primary != targets.end()) std::rotate(targets.begin(), primary, primary + 1);
  }
  std::vector<core::ScalarNoiseSettings> values;
  for (const auto& owner : targets)
    if (const auto* noise = core::node_noise_animation_target(editor_.session.displayed_document(), owner)) values.push_back(*noise);
  if (!values.empty()) {
    ensure_control();
    control_->setMixedSettings(values);
  }
  setVisible(!values.empty());
}

void NodeNoiseControls::finish(bool cancel) { if (cancel) gesture_.cancel(); else gesture_.commit(); }

}  // namespace vecto::ui::windows
