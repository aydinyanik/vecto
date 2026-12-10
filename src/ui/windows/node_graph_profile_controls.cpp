#include "node_graph_profile_controls.hpp"
#include "node_graph_profile_painter.hpp"
#include "node_graph_node_addresses.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::ui::windows {

std::vector<core::AnimationPropertyAddress> node_graph_profile_targets(std::vector<core::AnimationPropertyAddress> result) {
  for (auto& target : result) {
    const auto at = target.property.find(".profile.");
    if (at != std::string::npos) target.property.erase(at + 1, 8);
  }
  return result;
}
NodeGraphProfilePresentation node_graph_profile_presentation(core::EditorServices& editor,
    std::span<const core::AnimationPropertyAddress> targets, std::span<const core::Uuid> selected) {
  NodeGraphProfilePresentation result;
  const auto& document = editor.session.displayed_document();
  const auto* primary = targets.empty() ? nullptr : core::node_profile(document, targets.front().owner, targets.front().property);
  if (!primary) return result;
  result.points = *primary; result.exists = result.enabled = true; result.shared = primary->size();
  for (const auto& target : targets) {
    const auto* points = core::node_profile(document, target.owner, target.property);
    if (!points || points->empty()) { result.enabled = false; continue; }
    result.enabled &= core::animation_component_editable(editor.session.document(),
        {target.owner, core::node_profile_property(target.property, points->front().id, "value")});
    result.shared = std::min(result.shared, points->size()); result.topology |= points->size() != primary->size();
    if (points->size() == primary->size()) for (std::size_t p = 0; p < points->size(); ++p) {
      auto comparison = (*points)[p]; comparison.id = (*primary)[p].id; result.mixed |= comparison != (*primary)[p];
    }
  }
  if (!result.enabled) return result;
  for (const auto& id : selected) {
    const auto found = std::ranges::find(*primary, id, &core::SplineProfilePoint::id);
    if (found == primary->end()) continue;
    const auto index = static_cast<std::size_t>(found - primary->begin());
    for (const auto& target : targets) {
      const auto* points = core::node_profile(document, target.owner, target.property);
      const auto corresponding = points ? core::corresponding_profile_index(index, primary->size(), points->size()) : std::nullopt;
      if (!corresponding) { result.keys.clear(); return result; }
#define PROFILE_FIELD(ID, MEMBER, LOW, HIGH) if (core::profile_animation_field_used(ID, *corresponding, points->size())) result.keys.push_back({target.owner, core::node_profile_property(target.property, (*points)[*corresponding].id, ID)});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    }
  }
  return result;
}

NodeGraphProfileControls::NodeGraphProfileControls(core::EditorServices& editor, const core::PropertyGraphNode& node, Addresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed, QWidget* parent)
  : QTabWidget(parent), editor_(editor), addresses_(std::move(addresses)), changed_(std::move(changed)) {
  const bool curve_map = node.kind == core::PropertyGraphNodeKind::curve_map;
  // Curve Map shares the single shape-profile slot and its stable-point editing.
  const bool blend = node.kind == core::PropertyGraphNodeKind::blend_geometry || curve_map;
  const bool field = node.kind == core::PropertyGraphNodeKind::field;
  const auto& spec = node_graph_profile_spec(node.kind);
  setObjectName(spec.object_name); names_ = spec.names;
  const auto& labels = spec.labels;
  curves_.resize(names_.size());
  core::PropertyGraphNode field_defaults;
  if (field) (void)core::configure_graph_field(field_defaults, node.native_type);
  for (std::size_t i = 0; i < names_.size(); ++i) {
    auto* page = new QWidget(this);
    const auto& name = names_[i];
    auto* curve = curves_[i] = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::deformer,
        {}, name, field ? node.field_profiles[i] : blend ? node.shape_profile : node.trim_profiles[i], core::node_profile_minimum(name), core::node_profile_maximum(name), {},
        [this](auto) { keys_.refresh(); }, changed_, [this] { keys_.refresh(); changed_(); }, failed, page,
        [this, i](const auto& next, bool) { return editor_.node_graphs.set_graph_profiles(targets(i), next); }, field ? field_defaults.field_profiles[i] : curve_map ? core::default_curve_map_profile() : blend ? core::default_blend_profile() : core::default_trim_profile());
    curve->setWholeProfileApplyCallback([this, i](const auto& next, bool) { return editor_.node_graphs.set_graph_profiles(targets(i), next, true); });
    curve->setGestureCallbacks({.begin = [this, i, failed] {
      const auto result = editor_.session.begin_target_transaction("Edit Graph Profile", graph_edit_targets(editor_, targets(i)));
      if (!result.ok) failed(QString::fromStdString(result.message));
      return result.ok;
    }});
    curve->setAccessibleName((field ? "Field · " : curve_map ? "Curve Map · " : blend ? "Blend Geometry · " : "Trim Curve · ") + labels[i] + " profile");
    curve->setToolTip(field ? "Native Field response curve. Drag points/handles; double-click to add. Alt-click selected points to key." : blend ? "X: Source A to Source B. Y: shape and transform progress. Drag points/handles; double-click to add. Alt-click selected points to key." : "X: first to last iteration. Drag points/handles; double-click to add. Alt-click selected points to key.");
    auto* caption = new QLabel(labels[i] + spec.caption_suffix, page); caption->setBuddy(curve);
    const auto row = keys_.row(editor_, caption, {.animatable = true,
        .addresses = [this, i] { return keyAddresses(i); }, .compound = true}, changed_, failed, page);
    row.key->bindField(curve); layout_node_graph_profile_page(*page, *row.widget, *curve); addTab(page, labels[i]);
  }
  setNode(node);
  refresh();
}

void NodeGraphProfileControls::setNode(const core::PropertyGraphNode& node) {
  node_ = node;
  // A Field node offers only the curves its Field Type reads.
  const auto used = node_graph_profiles_used(node);
  for (std::size_t i = 0; i < used.size() && int(i) < count(); ++i) setTabVisible(int(i), used[i]);
  setCurrentIndex(node_graph_profile_tab(node, currentIndex()));
}

void NodeGraphProfileControls::refresh() {
  for (std::size_t i = 0; i < curves_.size(); ++i) {
    auto* curve = curves_[i]; const auto state = node_graph_profile_presentation(editor_, targets(i), {});
    if (state.exists) curve->setProfile(state.points);
    curve->setEnabled(state.enabled); curve->setProperty("vectoMixed", state.mixed || state.topology);
    curve->setCorrespondingPointCount(state.shared, state.topology);
  }
  keys_.refresh();
}

NodeGraphProfileView NodeGraphProfileControls::viewState() const {
  NodeGraphProfileView result; result.tab = currentIndex();
  for (const auto* curve : curves_) result.selected.push_back(curve->selected_point_ids());
  return result;
}
void NodeGraphProfileControls::restoreView(const NodeGraphProfileView& state) {
  setCurrentIndex(node_graph_profile_tab(node_, state.tab));
  for (std::size_t i = 0; i < curves_.size() && i < state.selected.size(); ++i)
    curves_[i]->restoreSelectedPoints(state.selected[i]);
}
bool NodeGraphProfileControls::editing() const {
  return std::ranges::any_of(curves_, [](const auto* curve) { return curve->gestureActive(); });
}
void NodeGraphProfileControls::cancel() { for (auto* curve : curves_) curve->cancelGesture(); }

std::vector<core::AnimationPropertyAddress> NodeGraphProfileControls::targets(std::size_t index) const {
  return node_graph_profile_targets(addresses_("profile." + names_[index]));
}

std::vector<core::AnimationPropertyAddress> NodeGraphProfileControls::keyAddresses(std::size_t index) const {
  return node_graph_profile_presentation(editor_, targets(index), curves_[index]->selected_point_ids()).keys;
}

}  // namespace vecto::ui::windows
