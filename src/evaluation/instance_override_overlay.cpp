#include "instance_override_overlay.hpp"

#include "vecto/core/evaluator.hpp"
#include "vecto/core/instance_overrides.hpp"

#include <algorithm>
#include <iomanip>
#include <memory>
#include <sstream>
#include <type_traits>

namespace vecto::core {

std::optional<Document> InstanceOverrideOverlays::walk_document(const Document& document, const InstanceIntent& instance,
                                                        std::vector<Uuid>& rejected) {
  std::vector<Uuid> targets;
  for (const auto& value : instance.overrides)
    if (const auto target = instance_override_target(document, instance, value);
        target && std::ranges::find(targets, *target) == targets.end())
      targets.push_back(*target);
  if (targets.empty()) return std::nullopt;
  if (scratch_document_ != document.id().text() || scratch_structure_ != document.structural_revision()) {
    scratch_ = document.with_node_overlay(nullptr);
    scratch_document_ = document.id().text();
    scratch_structure_ = document.structural_revision();
  }
  // The targets start from the values this walk reads, including an enclosing
  // Instance's overlay, and are restored once copied out.
  // Fill and stroke overrides replace the target's base appearance, the others its record.
  const auto overrides_kind = [&](const Uuid& node, bool appearance) {
    return std::ranges::any_of(instance.overrides, [&](const InstanceOverride& value) {
      return value.path.back() == node && value.property.starts_with("appearance.") == appearance;
    });
  };
  const auto restore = [&] {
    for (const auto& target : targets) {
      (void)scratch_.copy_node_record(document, target);
      (void)scratch_.copy_appearance_record(document, target);
    }
  };
  restore();
  const auto writes = write_instance_overrides(scratch_, instance);
  rejected.insert(rejected.end(), writes.rejected.begin(), writes.rejected.end());
  auto overlay = std::make_shared<detail::NodeOverlay>();
  if (const auto* enclosing = document.node_overlay()) *overlay = *enclosing;
  for (const auto& node : writes.nodes) {
    if (overrides_kind(node, false))
      if (auto record = scratch_.overlay_record(node)) overlay->records.insert_or_assign(node, std::move(*record));
    if (overrides_kind(node, true))
      if (auto appearance = scratch_.overlay_appearance(node)) overlay->appearances.insert_or_assign(node, std::move(appearance));
  }
  restore();
  return document.with_node_overlay(std::move(overlay));
}

namespace {

// Instances share a replay when their source, visibility, placement up to a translation
// (rotation, scale and skew) and active override values match.
std::string replay_key(const Document& document, const InstanceIntent& instance, AffineTransform placement,
                       bool include_hidden, bool paint_visible) {
  std::ostringstream linear;
  linear << std::setprecision(17) << placement.a << ',' << placement.b << ',' << placement.c << ',' << placement.d;
  std::string key = instance.source.text() + linear.str();
  key += include_hidden ? 'h' : '-';
  key += paint_visible ? 'v' : '-';
  for (const auto& value : instance.overrides) {
    if (!instance_override_target(document, instance, value)) continue;
    key += '\n';
    for (const auto& node : value.path) key += node.text();
    key += '|' + value.property + '=';
    std::visit([&](const auto& stored) {
      using T = std::decay_t<decltype(stored)>;
      if constexpr (std::is_same_v<T, std::string>) key += stored;
      else if constexpr (std::is_same_v<T, Color>) key += color_serialized(stored);
      else if constexpr (std::is_same_v<T, bool>) key += stored ? '1' : '0';
      else {
        std::ostringstream text;
        text << std::setprecision(17) << stored;
        key += text.str();
      }
    }, value.value);
  }
  return key;
}

bool subtree_unaffected(const Document& document, const Uuid& root, const std::unordered_set<Uuid>& affected) {
  if (affected.empty()) return true;
  std::vector<Uuid> pending{root};
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (affected.contains(id)) return false;
    if (const auto* children = document.children_of(id)) pending.insert(pending.end(), children->begin(), children->end());
  }
  return true;
}

}  // namespace

EvaluatedBranch InstanceOverrideOverlays::source_branch(WalkState& state, const Document& document,
    const InstanceIntent& instance, const std::unordered_set<Uuid>& affected, AffineTransform node_matrix,
    const Uuid& owner, bool include_hidden, bool paint_visible, const std::function<EvaluatedBranch()>& evaluate) {
  const auto key = replay_key(document, instance, node_matrix, include_hidden, paint_visible);
  if (const auto found = replays_.find(key); found != replays_.end()) {
    auto& replay = found->second;
    if (replay.document != document.id().text() ||
        (replay.checked_revision != document.mutation_revision() &&
         !subtree_unaffected(document, instance.source, affected))) {
      replays_.erase(found);
    } else {
      replay.checked_revision = document.mutation_revision();
      if (const auto offset = translation_between(replay.parent_matrix, node_matrix)) {
        auto items = DrawItemRuns{replay.runs}.translated(*offset).take();
        for (auto& item : items)
          if (item.owner == replay.owner) item.owner = owner;
        auto proxies = replay.proxies;
        for (auto& proxy : proxies) {
          if (proxy.owner == replay.owner) proxy.owner = owner;
          translate_proxy(proxy, *offset);
        }
        ++state.update.instance_replay_hits;
        return {DrawItemRuns{std::move(items)}, std::move(proxies), true, 0, replay.occurrences};
      }
    }
  }
  const bool clean = !state.warning && !state.nonfatal_warning;
  ++state.update.instance_replay_misses;
  auto branch = evaluate();
  // Paint-order markers move with their items; 3D layer, plane and light contexts
  // carry their owner and placement, so a source with them is walked per Instance.
  const bool flat = std::ranges::all_of(branch.occurrences, [](const EvaluatedOccurrence& record) {
    return std::holds_alternative<Layer3DPaintCommand>(record);
  });
  if (clean && !state.warning && !state.nonfatal_warning && branch.translatable && flat) {
    if (replays_.size() >= 256) replays_.clear();  // bounded: a few sources and override sets at a time
    replays_.insert_or_assign(key, Replay{instance.source, document.id().text(), document.mutation_revision(),
                                          node_matrix, owner, branch.items.runs(), branch.manipulation_proxies,
                                          branch.occurrences});
  }
  return branch;
}

void InstanceOverrideOverlays::drop_replays(const Uuid& source) {
  std::erase_if(replays_, [&](const auto& entry) { return entry.second.source == source; });
}

InstanceOverlaysSlot::InstanceOverlaysSlot() = default;
InstanceOverlaysSlot::~InstanceOverlaysSlot() = default;
InstanceOverlaysSlot::InstanceOverlaysSlot(const InstanceOverlaysSlot&) noexcept {}
InstanceOverlaysSlot& InstanceOverlaysSlot::operator=(const InstanceOverlaysSlot&) noexcept {
  value.reset();
  return *this;
}
InstanceOverlaysSlot::InstanceOverlaysSlot(InstanceOverlaysSlot&&) noexcept = default;
InstanceOverlaysSlot& InstanceOverlaysSlot::operator=(InstanceOverlaysSlot&&) noexcept = default;

void InstanceOverlaysSlot::clear() noexcept {
  if (value) value->clear();
}

void InstanceOverlaysSlot::drop_replays(const Uuid& source) {
  if (value) value->drop_replays(source);
}

InstanceOverrideOverlays& InstanceOverlaysSlot::get() {
  if (!value) value = std::make_unique<InstanceOverrideOverlays>();
  return *value;
}

}  // namespace vecto::core
