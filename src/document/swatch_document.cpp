#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/swatch.hpp"
#include "swatch_internal.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <utility>

namespace vecto::core {
namespace {

template <class Items>
auto* find_by_id(Items& items, const Uuid& id) noexcept {
  const auto found = std::ranges::find(items, id, &std::ranges::range_value_t<Items>::id);
  return found == items.end() ? nullptr : &*found;
}

bool linkable_type(SwatchType type) noexcept { return type != SwatchType::plain; }

void append_unique(std::vector<Uuid>& values, const std::vector<Uuid>& added) {
  for (const auto& value : added)
    if (std::ranges::find(values, value) == values.end()) values.push_back(value);
}

}  // namespace

const SwatchIntent* SwatchFamily::find_swatch(const Uuid& id) const noexcept {
  return id.empty() ? nullptr : find_by_id(doc().swatches_->swatches, id);
}

const SwatchGroupIntent* SwatchFamily::find_swatch_group(const Uuid& id) const noexcept {
  return id.empty() ? nullptr : find_by_id(doc().swatches_->groups, id);
}

Uuid SwatchFamily::create_swatch(SwatchIntent swatch) {
  if (swatch.id.empty()) swatch.id = make_uuid_v7();
  if (!is_uuid_v7(swatch.id.text()) || find_swatch(swatch.id) || doc().contains_node(swatch.id) ||
      swatch.name.empty() || (!swatch.group.empty() && !find_swatch_group(swatch.group)))
    return {};
  if (swatch.kind == SwatchKind::gradient) {
    for (auto& stop : swatch.stops) if (stop.id.empty()) stop.id = make_uuid_v7();
    std::ranges::stable_sort(swatch.stops, [](const GradientStop& a, const GradientStop& b) {
      return std::tie(a.offset, a.id.text()) < std::tie(b.offset, b.id.text());
    });
    if (!valid_swatch_stops(swatch.stops)) return {};
    swatch.color = swatch.stops.front().color;
  } else if (!swatch.stops.empty() || !valid_color(swatch.color)) {
    return {};
  }
  const auto id = swatch.id;
  doc().swatches_->swatches.push_back(std::move(swatch));
  doc().mark_paint_changed({});
  return id;
}

Uuid SwatchFamily::create_swatch_group(std::string name) {
  if (name.empty()) return {};
  SwatchGroupIntent group{make_uuid_v7(), std::move(name)};
  const auto id = group.id;
  doc().swatches_->groups.push_back(std::move(group));
  doc().mark_paint_changed({});
  return id;
}

bool SwatchFamily::rename_swatch(const Uuid& id, std::string name) {
  auto* swatch = find_by_id(doc().swatches_->swatches, id);
  if (!swatch || name.empty()) return false;
  if (swatch->name == name) return true;
  swatch->name = std::move(name);
  doc().mark_paint_changed({});
  return true;
}

bool SwatchFamily::set_swatch_source(const Uuid& id, std::optional<SwatchLibrarySource> source) {
  auto* swatch = find_by_id(doc().swatches_->swatches, id);
  if (!swatch || (source && (source->library.empty() || !is_uuid_v7(source->swatch.text())))) return false;
  swatch->source = std::move(source);
  return true;
}

bool SwatchFamily::rename_swatch_group(const Uuid& id, std::string name) {
  auto* group = find_by_id(doc().swatches_->groups, id);
  if (!group || name.empty()) return false;
  if (group->name == name) return true;
  group->name = std::move(name);
  doc().mark_paint_changed({});
  return true;
}

bool SwatchFamily::set_swatch_group_collapsed(const Uuid& id, bool collapsed) {
  auto* group = find_by_id(doc().swatches_->groups, id);
  if (!group) return false;
  group->collapsed = collapsed;
  return true;  // Presentation state: saved, but never an evaluation input.
}

Uuid SwatchFamily::duplicate_swatch(const Uuid& id) {
  const auto* source = find_swatch(id);
  if (!source) return {};
  auto copy = *source;
  copy.id = make_uuid_v7();
  copy.name += " copy";
  const auto position = std::ranges::find(doc().swatches_->swatches, id, &SwatchIntent::id) + 1;
  const auto copy_id = copy.id;
  doc().swatches_->swatches.insert(position, std::move(copy));
  // The copy starts with the same authored animation as its source.
  std::vector<AnimationTrack> tracks;
  for (const auto& track : doc().base_animation_tracks()) if (track.owner == id) tracks.push_back(track);
  for (const auto& track : tracks) (void)doc().paste_animation_track(track, {copy_id, track.property});
  // Gradient stops keep their color links in the copy.
  std::vector<SwatchLink> stop_links;
  for (const auto& link : doc().swatches_->links)
    if (link.target.owner == id) stop_links.push_back({{copy_id, link.target.property}, link.swatch, link.resolved});
  doc().swatches_->links.insert(doc().swatches_->links.end(), stop_links.begin(), stop_links.end());
  doc().mark_paint_changed({});
  return copy_id;
}

bool SwatchFamily::move_swatch(const Uuid& id, const Uuid& group, std::size_t index) {
  const auto found = std::ranges::find(doc().swatches_->swatches, id, &SwatchIntent::id);
  if (found == doc().swatches_->swatches.end() || (!group.empty() && !find_swatch_group(group))) return false;
  auto moved = std::move(*found);
  doc().swatches_->swatches.erase(found);
  moved.group = group;
  auto position = doc().swatches_->swatches.end();
  std::size_t seen = 0;
  for (auto it = doc().swatches_->swatches.begin(); it != doc().swatches_->swatches.end(); ++it) {
    if (it->group != group) continue;
    if (seen++ == index) { position = it; break; }
    position = std::next(it);  // After the last member when index is past the end.
  }
  doc().swatches_->swatches.insert(position, std::move(moved));
  doc().mark_paint_changed({});
  return true;
}

bool SwatchFamily::reorder_swatches(const std::vector<Uuid>& order) {
  if (order.size() != doc().swatches_->swatches.size()) return false;
  std::vector<SwatchIntent> sorted;
  sorted.reserve(order.size());
  for (const auto& id : order) {
    const auto* swatch = find_swatch(id);
    if (!swatch || std::ranges::find(sorted, id, &SwatchIntent::id) != sorted.end()) return false;
    sorted.push_back(*swatch);
  }
  if (sorted == doc().swatches_->swatches) return true;
  doc().swatches_->swatches = std::move(sorted);
  doc().mark_paint_changed({});
  return true;
}

namespace {
// The process appearance of `ink` uses: the Spot swatch's alternate at the tint.
Color process_ink_use(Color alternate, Color use) {
  InkTable table{{{use.ink, alternate}}};
  const auto* previous = std::exchange(detail::active_ink_table, &table);
  const auto result = color_math::ink_appearance(use);
  detail::active_ink_table = previous;
  return result;
}
// Converts every unlinked paint use of a named ink into process color, keeping
// tint and alpha. Used when its Spot swatch stops being an ink.
void convert_ink_uses_to_process(Document& document, const SwatchIntent& swatch, std::vector<Uuid>& owners) {
  for (const auto& address : document_color_addresses(document)) {
    if (swatch_link(document, address)) continue;
    const auto value = animation_base_value(document, address.owner, address.property);
    const auto* color = value ? std::get_if<Color>(&*value) : nullptr;
    if (!color || !color_space_ink(color->space) || color->ink != swatch.id) continue;
    if (apply_graph_property_sample(document, {{}, address.owner, address.property, process_ink_use(swatch.color, *color)}))
      append_unique(owners, animation_affected_owners(document, address.owner));
  }
}
}  // namespace

bool SwatchFamily::set_swatch_color(const Uuid& id, Color color) {
  auto* swatch = find_by_id(doc().swatches_->swatches, id);
  if (!swatch || !valid_color(color)) return false;
  if (swatch->kind != SwatchKind::color) return false;
  if (swatch->color == color) return true;
  swatch->color = color;
  for (auto& link : doc().swatches_->links) if (link.swatch == id) link.resolved = color;
  refresh_gradient_link_values();  // Gradient swatches whose stops link to this color.
  doc().mark_paint_changed(swatch_using_objects(doc(), id));
  return true;
}

std::size_t SwatchFamily::link_swatch(const Uuid& swatch_id,
                                      const std::vector<AnimationPropertyAddress>& targets) {
  const auto* swatch = find_swatch(swatch_id);
  if (!swatch || !linkable_type(swatch->type)) return 0;
  if (swatch->kind == SwatchKind::gradient) return link_gradient_swatch(swatch_id, targets);
  std::vector<Uuid> owners;
  std::size_t linked = 0;
  for (const auto& requested : targets) {
    const auto target = canonical_color_address(doc(), requested);
    if (!swatch_linkable(doc(), target)) continue;
    const auto existing = std::ranges::find(doc().swatches_->links, target, &SwatchLink::target);
    if (existing != doc().swatches_->links.end()) {
      if (existing->swatch == swatch_id) continue;
      existing->swatch = swatch_id;
      existing->resolved = swatch->color;
    } else {
      doc().swatches_->links.push_back({target, swatch_id, swatch->color});
    }
    ++linked;
    append_unique(owners, animation_affected_owners(doc(), target.owner));
  }
  if (linked) { refresh_gradient_link_values(); doc().mark_paint_changed(std::move(owners)); }
  return linked;
}

std::size_t SwatchFamily::unlink_swatch(const std::vector<AnimationPropertyAddress>& targets,
                                       double frame) {
  std::vector<Uuid> owners;
  std::size_t unlinked = 0;
  for (const auto& requested : targets) {
    if (gradient_swatch_link(doc(), requested)) {  // Gradient fields unlink their stops.
      unlinked += unlink_gradient_swatch({requested}, frame);
      continue;
    }
    const auto* link = swatch_link(doc(), requested);
    if (!link) continue;
    const auto target = link->target;
    const auto* swatch = find_swatch(link->swatch);
    // Keep the value the link displays: the swatch's animation at `frame`.
    auto value = !swatch ? link->resolved
        : std::isfinite(frame) ? sampled_swatch_color(doc(), swatch->id, frame).value_or(swatch->color)
                               : swatch->color;
    if (swatch && swatch->type == SwatchType::spot) {
      // Unlinking keeps the physical ink: the use retains its identity and tint.
      double tint = 1.0, alpha = value.alpha;
      if (const auto base = animation_base_value(doc(), target.owner, target.property))
        if (const auto* color = std::get_if<Color>(&*base); color && color_space_ink(color->space) && color->ink == swatch->id) {
          tint = color->red;
          alpha = color->alpha;
        }
      value = ink_color(swatch->id, tint, alpha);
    }
    std::erase_if(doc().swatches_->links, [&](const SwatchLink& item) { return item.target == target; });
    // Keep the resolved value as local intent. A dormant target has no field.
    if (animatable_property_type(doc(), target.owner, target.property) == AnimationValueType::color &&
        apply_graph_property_sample(doc(), {{}, target.owner, target.property, value}))
    ++unlinked;
    append_unique(owners, animation_affected_owners(doc(), target.owner));
  }
  if (unlinked) { refresh_gradient_link_values(); doc().mark_paint_changed(std::move(owners)); }
  return unlinked;
}

bool SwatchFamily::set_swatch_type(const Uuid& id, SwatchType type, double frame) {
  auto* swatch = find_by_id(doc().swatches_->swatches, id);
  if (!swatch) return false;
  if (swatch->type == type) return true;
  if (!linkable_type(type)) {
    std::vector<AnimationPropertyAddress> uses;
    for (const auto& link : doc().swatches_->links) if (link.swatch == id) uses.push_back(link.target);
    for (const auto& link : doc().swatches_->gradient_links) if (link.swatch == id) uses.push_back(link.target);
    (void)unlink_swatch(uses, frame);
  }
  std::vector<Uuid> owners;
  if (swatch->type == SwatchType::spot) convert_ink_uses_to_process(doc(), *find_by_id(doc().swatches_->swatches, id), owners);
  find_by_id(doc().swatches_->swatches, id)->type = type;
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool SwatchFamily::delete_swatches(const std::vector<Uuid>& ids, double frame) {
  if (ids.empty() || !std::ranges::all_of(ids, [&](const Uuid& id) { return find_swatch(id); }))
    return false;
  std::vector<Uuid> owners;
  std::vector<AnimationPropertyAddress> uses;
  for (const auto& id : ids) append_unique(owners, swatch_using_objects(doc(), id));
  for (const auto& link : doc().swatches_->links)
    if (std::ranges::find(ids, link.swatch) != ids.end()) uses.push_back(link.target);
  for (const auto& link : doc().swatches_->gradient_links)
    if (std::ranges::find(ids, link.swatch) != ids.end()) uses.push_back(link.target);
  (void)unlink_swatch(uses, frame);
  // Deleting a Spot swatch removes its ink: remaining uses become process color.
  for (const auto& id : ids)
    if (const auto* swatch = find_swatch(id); swatch && swatch->type == SwatchType::spot)
      convert_ink_uses_to_process(doc(), *swatch, owners);
  // Stop color links owned by deleted gradient swatches go with them.
  std::erase_if(doc().swatches_->links, [&](const SwatchLink& link) {
    return std::ranges::find(ids, link.target.owner) != ids.end();
  });
  std::erase_if(doc().swatches_->swatches, [&](const SwatchIntent& swatch) {
    return std::ranges::find(ids, swatch.id) != ids.end();
  });
  std::erase_if(doc().mutable_animation_tracks(), [&](const AnimationTrack& track) {
    return std::ranges::find(ids, track.owner) != ids.end();
  });
  doc().mark_paint_changed(std::move(owners));
  return true;
}

bool SwatchFamily::delete_swatch_group(const Uuid& id, bool delete_members) {
  if (!find_swatch_group(id)) return false;
  std::vector<Uuid> members, owners;
  for (const auto& swatch : doc().swatches_->swatches) if (swatch.group == id) members.push_back(swatch.id);
  if (delete_members && !members.empty()) {
    for (const auto& member : members) append_unique(owners, swatch_using_objects(doc(), member));
    (void)delete_swatches(members);
  }
  for (auto& swatch : doc().swatches_->swatches) if (swatch.group == id) swatch.group = {};
  std::erase_if(doc().swatches_->groups, [&](const SwatchGroupIntent& group) { return group.id == id; });
  doc().mark_paint_changed(std::move(owners));
  return true;
}

std::size_t SwatchFamily::replace_swatch(const Uuid& from, const Uuid& to) {
  const auto* target = find_swatch(to);
  const auto* source = find_swatch(from);
  if (from == to || !source || !target || !linkable_type(target->type) || source->kind != target->kind) return 0;
  std::vector<Uuid> owners = swatch_using_objects(doc(), from);
  std::size_t relinked = 0;
  for (auto& link : doc().swatches_->links) {
    if (link.swatch != from) continue;
    link.swatch = to;
    link.resolved = target->color;
    ++relinked;
  }
  for (auto& link : doc().swatches_->gradient_links) {
    if (link.swatch != from) continue;
    link.swatch = to;
    ++relinked;
  }
  if (relinked) { refresh_gradient_link_values(); doc().mark_paint_changed(std::move(owners)); }
  return relinked;
}

void SwatchFamily::note_recent_color(Color color) {
  if (!valid_color(color)) return;
  auto& recent = doc().swatches_->recent;
  std::erase(recent, color);
  recent.insert(recent.begin(), color);
  if (recent.size() > kRecentColorLimit) recent.resize(kRecentColorLimit);
}

void SwatchFamily::set_recent_colors(std::vector<Color> colors) {
  std::erase_if(colors, [](const Color& color) { return !valid_color(color); });
  if (colors.size() > kRecentColorLimit) colors.resize(kRecentColorLimit);
  doc().swatches_->recent = std::move(colors);
}

bool has_unresolved_swatch_links(const Document& document) noexcept {
  return (!document.swatches_->links.empty() || !document.swatches_->gradient_links.empty()) &&
         !document.swatch_links_resolved_;
}

void resolve_swatch_links(Document& document) {
  // Static evaluation has no frame: links resolve to swatch base values.
  std::vector<AnimationSample> samples;
  append_swatch_link_samples(document, std::nan(""), samples);
  for (const auto& sample : samples)
    (void)(apply_gradient_swatch_link_sample(document, sample) || apply_graph_property_sample(document, sample));
  // Resolved even when a sample no longer applies (its swatch or owner was deleted):
  // evaluation resolves a copy and evaluates it again, so this must always end.
  document.swatch_links_resolved_ = true;
}


const DocumentSwatches& SwatchFamily::swatches() const noexcept { return *doc().swatches_; }

DocumentSwatches& SwatchFamily::mutable_swatches() { return doc().swatches_.write(); }

SwatchIntent* SwatchFamily::mutable_resource(const SwatchIntent* found) {
  const auto at = static_cast<std::size_t>(found - std::as_const(doc().swatches_)->swatches.data());
  return &doc().swatches_.write().swatches[at];
}

SwatchGroupIntent* SwatchFamily::mutable_resource(const SwatchGroupIntent* found) {
  const auto at = static_cast<std::size_t>(found - std::as_const(doc().swatches_)->groups.data());
  return &doc().swatches_.write().groups[at];
}

}  // namespace vecto::core
