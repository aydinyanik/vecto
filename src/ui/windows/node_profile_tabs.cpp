#include "node_profile_tabs.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/field_commands.hpp"

namespace vecto::ui::windows {

NodeProfileTabs::NodeProfileTabs(core::EditorServices& editor, std::vector<Profile> profiles, QString object_name,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent,
    std::function<void()> preview)
  : QTabWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(preview ? std::move(preview) : changed_), failed_(std::move(failed)),
      profiles_(std::move(profiles)), pages_(profiles_.size()) {
  setObjectName(std::move(object_name));
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 4, 4, 4); layout->setSpacing(4);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    if (profiles_[i].controls) layout->addWidget(profiles_[i].controls);
    pages_[i] = new QWidget(page);
    auto* curves = new QVBoxLayout(pages_[i]);
    curves->setContentsMargins(0, 0, 0, 0); curves->setSpacing(4);
    layout->addWidget(pages_[i]); layout->addStretch();
    addTab(page, profiles_[i].label);
  }
}

void NodeProfileTabs::refresh() {
  std::vector<core::Uuid> targets;
  const auto add = [&](const core::Uuid& id) {
    if (!profiles_.empty() && core::node_profile(editor_.session.displayed_document(), id, profiles_.front().name) &&
        std::ranges::find(targets, id) == targets.end()) targets.push_back(id);
  };
  if (editor_.session.inspected_selection().primary) add(*editor_.session.inspected_selection().primary);
  for (const auto& id : editor_.session.inspected_selection().ordered) add(id);
  setVisible(!targets.empty());
  if (targets == targets_ && editor_.session.transaction_active()) { keys_.refresh(); return; }
  std::vector<std::string> structure;
  for (const auto& target : targets) for (const auto& profile : profiles_)
    if (core::node_profile(editor_.session.displayed_document(), target, profile.name)) {
      structure.push_back(target.text()); structure.push_back(profile.name);
    }
  if (refresh_.update(editor_, {}, std::move(structure), true)) {
    for (auto* page : pages_) InspectorRefresh::refresh_animation(page);
    return;
  }
  targets_ = targets;
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    auto* layout = static_cast<QVBoxLayout*>(pages_[i]->layout());
    while (auto* item = layout->takeAt(0)) {
      if (auto* widget = item->widget()) {
        // A curve's commit callback can refresh us from inside its mouse event.
        // Keep that widget alive until the event has returned.
        widget->hide();
        widget->deleteLater();
      }
      delete item;
    }
    if (targets.empty()) continue;
    const std::string profile = profiles_[i].name;
    const auto* points = core::node_profile(editor_.session.displayed_document(), targets.front(), profile);
    if (!points) continue;
    // An empty noise remap is an identity; it shows the default line, whose points
    // the first edit adds.
    const auto fallback = core::noise_node_profile(profile) ? core::default_noise_remap()
                                                           : std::vector<core::SplineProfilePoint>{};
    const auto shown = [fallback](const std::vector<core::SplineProfilePoint>& value) {
      return value.empty() ? fallback : value;
    };
    const auto selection_key = targets.front().text() + profile;
    auto* curve = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::deformer,
        targets.front(), profile, shown(*points), core::node_profile_minimum(profile), core::node_profile_maximum(profile), selections_[selection_key],
        [this, selection_key](auto selected) { selections_[selection_key] = std::move(selected); keys_.refresh(); },
        changed_, [this] { keys_.refresh(); preview_(); }, failed_, pages_[i],
        [this, targets, profile](const auto& next, bool) { return editor_.fields.set_node_profiles(targets, profile, next); },
        // Noise value remaps reset to the editor's linear -1..1 default.
        core::noise_node_profile(profile) ? std::nullopt : std::optional{
        profile=="sound-envelope" ? core::default_sound_envelope() :
        profile=="sound-response" ? core::default_sound_response() :
         profile=="spirograph-radius" ? core::default_spirograph_profile() :
         profile.starts_with("blend-") ? core::default_blend_profile() :
          profile.starts_with("trail-") ? core::default_trail_remap() :
          profile.starts_with("particle-trail-") ? core::default_particle_trail_profile() :
          profile == "halftone-remap" ? core::default_halftone_remap() :
          (profile.starts_with("particle-") || profile.starts_with("trim-") || profile.starts_with("spline-")) ? core::default_trim_profile() : core::default_radial_profile()});
    curve->setWholeProfileApplyCallback([this, targets, profile](const auto& next, bool) {
      return editor_.fields.set_node_profiles(targets, profile, next, true);
    });
    refresh_.bind_sampled([this, curve, targets, i, shown] {
      const auto& profile = profiles_[i];
      const auto* points = core::node_profile(editor_.session.displayed_document(), targets.front(), profile.name);
      if (!points) return;
      bool compatible = true, mixed = false, endpoints_only = false;
      auto shared_count = points->size();
      for (const auto& owner : targets) {
        const auto* other = core::node_profile(editor_.session.displayed_document(), owner, profile.name);
        if (!other) { compatible = false; continue; }
        shared_count = std::min(shared_count, other->size());
        if (other->size() != points->size()) {
          if (points->size() >= 2 && other->size() >= 2)
            endpoints_only = mixed = true;
          else compatible = false;
          continue;
        }
        for (std::size_t p = 0; p < points->size(); ++p) {
          auto comparison = (*other)[p]; comparison.id = (*points)[p].id;
          mixed |= comparison != (*points)[p];
        }
      }
      curve->setProfile(shown(*points));
      curve->setProperty("vectoMixed", mixed);
      curve->setEnabled(compatible);
      curve->setCorrespondingPointCount(shared_count, endpoints_only);
      curve->setToolTip(!compatible ? QStringLiteral("Selected curves need matching point counts for simultaneous editing.") :
          endpoints_only ? profile.tooltip + QStringLiteral(" Different point counts: endpoints and shared interior ordinals edit/key together. Unmatched points stay owner-local. Reset cannot remove animated points.") : profile.tooltip);
    });
    const QPointer<SplineProfileEditor> guarded = curve;
    auto addresses = [this, targets, profile, guarded] {
      std::vector<core::AnimationPropertyAddress> result;
      const auto& doc = editor_.session.displayed_document();
      const auto* primary = core::node_profile(doc, targets.front(), profile);
      if (!guarded || !guarded->isEnabled() || !primary) return result;
      for (const auto& selected : guarded->selected_point_ids()) {
        const auto found = std::ranges::find(*primary, selected, &core::SplineProfilePoint::id);
        if (found == primary->end()) continue;
        const auto index = static_cast<std::size_t>(found - primary->begin());
        for (const auto& owner : targets) {
          const auto* points = core::node_profile(doc, owner, profile);
          if (!points || points->empty()) return std::vector<core::AnimationPropertyAddress>{};
          const auto corresponding = core::corresponding_profile_index(index, primary->size(), points->size());
          if (!corresponding) return std::vector<core::AnimationPropertyAddress>{};
          const auto mapped = *corresponding;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if (core::profile_animation_field_used(ID,mapped,points->size())) result.push_back({owner,core::node_profile_property(profile,(*points)[mapped].id,ID)});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
        }
      }
      return result;
    };
    auto* caption = new QLabel(profile.starts_with("particle-trail-") ? profiles_[i].label + QStringLiteral(" / Particle to Tail") :
        profile.starts_with("particle-") ? profiles_[i].label + QStringLiteral(" / Normalized Age") :
        profile.starts_with("sound-") ? QStringLiteral("Influence") :
        profile.starts_with("blend-") ? profiles_[i].label + QStringLiteral(" / Blend Progress") :
        profile.starts_with("trim-") ? profiles_[i].label + QStringLiteral(" / Iterations")
                                                          : QStringLiteral("Strength / Radius"), pages_[i]);
    caption->setBuddy(curve);
    const auto bound = keys_.row(editor_, caption,
        {.animatable = true, .addresses = std::move(addresses), .compound = true}, changed_, failed_, pages_[i]);
    bound.key->bindField(curve);
    layout->addWidget(bound.widget); layout->addWidget(curve);
  }
  keys_.refresh();
}

}  // namespace vecto::ui::windows
