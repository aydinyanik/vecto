#include "noise_remap_editor.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/deformer_commands.hpp"

namespace vecto::ui::windows {

NoiseRemapEditor::NoiseRemapEditor(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void(QString)> failed, QWidget* parent,
                 std::function<void()> preview)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      preview_(preview ? std::move(preview) : changed_), failed_(std::move(failed)) {
  setObjectName(QStringLiteral("noiseValueRemap"));
  layout_ = new QVBoxLayout(this); layout_->setContentsMargins(0, 0, 0, 0);
}

void NoiseRemapEditor::refresh() {
  if (curve_ && curve_->gestureActive()) { if (key_) key_->refresh(); return; }
  std::vector<core::Uuid> targets;
  const auto add = [&](const core::Uuid& id) {
    const auto* node = editor_.session.displayed_document().find_bend(id);
    if (node && node->kind == core::DeformerKind::noise && std::ranges::find(targets, id) == targets.end())
      targets.push_back(id);
  };
  if (editor_.session.inspected_selection().primary) add(*editor_.session.inspected_selection().primary);
  for (const auto& id : editor_.session.inspected_selection().ordered) add(id);
  setVisible(!targets.empty());
  if (targets.empty()) return;
  std::vector<std::string> structure;
  for (const auto& id : targets) structure.push_back(id.text());
  if (refresh_.update(editor_, {}, std::move(structure), true)) {
    refresh_profile(targets); if (key_) key_->refresh(); return;
  }
  std::vector<core::Uuid> selection;
  if (curve_) {
    if (current_ == targets.front()) selection = curve_->selected_point_ids();
    layout_->removeWidget(curve_); curve_->hide(); curve_->deleteLater();
  }
  current_ = targets.front();
  curve_ = new SplineProfileEditor(editor_, SplineProfileEditor::Owner::noise, targets.front(),
      "noise.remap", editor_.session.displayed_document().find_bend(targets.front())->noise.remap,
      -1.0, 1.0, std::move(selection), [this](auto) { if (key_) key_->refresh(); },
      [this] { QTimer::singleShot(0, this, [this] {
        const QPointer<NoiseRemapEditor> alive(this); changed_(); if (alive) refresh();
      }); }, [this] { if (key_) key_->refresh(); preview_(); }, failed_, this,
      [this, targets](const auto& points, bool) { return apply(targets, points); });
  curve_->setAccessibleName(QStringLiteral("Noise Value Remap Bézier profile"));
  curve_->setAdjacentHandleBounds(false);
  curve_->setWholeProfileApplyCallback([this, targets](const auto& points, bool) { return apply(targets, points, true); });
  refresh_profile(targets);
  key_ = bind_authored_key(editor_, {.animatable = true, .label = QStringLiteral("Noise Value Remap"),
    .addresses = [this, targets] {
      std::vector<core::AnimationPropertyAddress> result;
      if (!curve_ || !curve_->isEnabled()) return result;
      const auto* primary = editor_.session.document().find_bend(targets.front());
      if (!primary) return result;
      for (const auto& id : curve_->selected_point_ids()) {
        const auto found = std::ranges::find(primary->noise.remap, id, &core::SplineProfilePoint::id);
        if (found == primary->noise.remap.end()) continue;
        const auto index = static_cast<std::size_t>(found - primary->noise.remap.begin());
        for (const auto& owner : targets) {
          const auto* other = editor_.session.document().find_bend(owner);
          if (!other || other->noise.remap.size() < 2) return std::vector<core::AnimationPropertyAddress>{};
          const auto corresponding = core::corresponding_profile_index(index, primary->noise.remap.size(), other->noise.remap.size());
          if (!corresponding) return std::vector<core::AnimationPropertyAddress>{};
          const auto mapped = *corresponding;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) if(core::profile_animation_field_used(ID,mapped,other->noise.remap.size())) result.push_back({owner,core::deformer_noise_profile_property(other->noise.remap[mapped].id,ID)});
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
        }
      }
      return result;
    }, .compound = true}, changed_, failed_, curve_, curve_);
  layout_->addWidget(curve_); key_->refresh();
}

void NoiseRemapEditor::refresh_profile(const std::vector<core::Uuid>& targets) {
  const auto& first = editor_.session.displayed_document().find_bend(targets.front())->noise.remap;
  bool compatible = true, mixed = false, endpoints_only = false;
  auto shared_count = first.size();
  for (const auto& id : targets) {
    const auto& other = editor_.session.displayed_document().find_bend(id)->noise.remap;
    shared_count = std::min(shared_count, other.size());
    if (other.size() != first.size()) {
      endpoints_only = true;
      compatible &= first.size() >= 2 && other.size() >= 2;
      continue;
    }
    for (std::size_t i = 0; i < first.size(); ++i) {
      auto point = other[i]; point.id = first[i].id; mixed |= point != first[i];
    }
  }
  curve_->setProfile(first);
  curve_->setEnabled(compatible);
  curve_->setCorrespondingPointCount(shared_count, endpoints_only);
  curve_->setProperty("vectoMixed", mixed || endpoints_only || !compatible);
  curve_->setToolTip(!compatible ? QStringLiteral("Noise remaps need authored endpoints for simultaneous editing.") :
      endpoints_only ? QStringLiteral("Different point counts: endpoints and shared interior ordinals edit/key together; unmatched points stay owner-local. Reset cannot remove animated points.") :
      QStringLiteral("Signed Noise value remap"));
}

core::ActionResult NoiseRemapEditor::apply(const std::vector<core::Uuid>& targets,
    const std::vector<core::SplineProfilePoint>& points, bool replace_values) {
  return editor_.deformers.set_noise_remaps(targets, points, replace_values);
}

}  // namespace vecto::ui::windows
