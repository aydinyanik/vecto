// SWATCH-003 swatch transfer between documents (paste, ASE import, library use and
// library edits), collision naming and user library storage.
#include "vecto/core/document_codec.hpp"
#include "vecto/core/swatch_exchange.hpp"
#include "vecto/core/color_exposure.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluated_shared_vector.hpp"
#include "vecto/core/swatch.hpp"

#include <algorithm>
#include <system_error>

namespace vecto::core {
namespace {
std::vector<AnimationTrack> swatch_tracks(const Document& document, const Uuid& id) {
  std::vector<AnimationTrack> tracks;
  for (const auto& track : document.base_animation_tracks()) if (track.owner == id) tracks.push_back(track);
  return tracks;
}

// Track intent without identities, for value comparison across documents.
std::vector<AnimationTrack> anonymous_tracks(const Document& document, const Uuid& id) {
  auto tracks = swatch_tracks(document, id);
  for (auto& track : tracks) {
    track.id = {};
    track.owner = {};
    for (auto& key : track.keys) key.id = {};
  }
  std::ranges::sort(tracks, {}, &AnimationTrack::property);
  return tracks;
}

std::vector<SwatchLink> stop_links(const Document& document, const Uuid& id) {
  std::vector<SwatchLink> links;
  for (const auto& link : document.swatches.swatches().links) if (link.target.owner == id) links.push_back(link);
  return links;
}

bool name_taken(const Document& document, std::string_view name) {
  return std::ranges::any_of(document.swatches.swatches().swatches, [&](const SwatchIntent& swatch) {
    return swatch.name == name;
  });
}

std::optional<Uuid> find_named_identical(const Document& source, const SwatchIntent& swatch,
                                         const Document& target, std::string_view name) {
  for (const auto& candidate : target.swatches.swatches().swatches)
    if (candidate.name == name && swatches_identical(source, swatch.id, target, candidate.id)) return candidate.id;
  return std::nullopt;
}

Uuid target_group(const Document& source, const Uuid& group, Document& target) {
  const auto* found = source.swatches.find_swatch_group(group);
  if (!found) return {};
  for (const auto& existing : target.swatches.swatches().groups) if (existing.name == found->name) return existing.id;
  return target.swatches.create_swatch_group(found->name);
}
}  // namespace

std::string swatch_collision_name(const Document& target, std::string_view name, std::string_view source_label) {
  const auto base = std::string(name) + " (" + std::string(source_label.empty() ? "Pasted" : source_label) + ")";
  if (!name_taken(target, base)) return base;
  for (std::size_t counter = 2;; ++counter) {
    auto numbered = base + " " + std::to_string(counter);
    if (!name_taken(target, numbered)) return numbered;
  }
}

bool swatches_identical(const Document& a, const Uuid& first, const Document& b, const Uuid& second) {
  const auto* left = a.swatches.find_swatch(first);
  const auto* right = b.swatches.find_swatch(second);
  if (!left || !right || left->kind != right->kind || left->type != right->type) return false;
  if (left->kind == SwatchKind::color ? left->color != right->color
                                      : !std::ranges::equal(left->stops, right->stops, [](const auto& x, const auto& y) {
                                          // Every authored stop value except its identity.
                                          return x.offset == y.offset && x.color == y.color &&
                                              x.interpolation == y.interpolation && x.midpoint == y.midpoint;
                                        }))
    return false;
  // Stop color links: linked swatches must match by name and value.
  const auto left_links = stop_links(a, first), right_links = stop_links(b, second);
  if (left_links.size() != right_links.size()) return false;
  for (const auto& link : left_links) {
    const auto stop = std::ranges::find_if(left->stops, [&](const GradientStop& value) {
      return swatch_stop_property(value.id, "color") == link.target.property;
    });
    if (stop == left->stops.end()) return false;
    const auto index = static_cast<std::size_t>(stop - left->stops.begin());
    const auto property = swatch_stop_property(right->stops[index].id, "color");
    const auto other = std::ranges::find_if(right_links, [&](const SwatchLink& value) {
      return value.target.property == property;
    });
    if (other == right_links.end()) return false;
    const auto* x = a.swatches.find_swatch(link.swatch);
    const auto* y = b.swatches.find_swatch(other->swatch);
    if (!x || !y || x->name != y->name || x->kind != SwatchKind::color ||
        y->kind != SwatchKind::color || x->type != y->type || x->color != y->color ||
        anonymous_tracks(a, x->id) != anonymous_tracks(b, y->id)) return false;
  }
  return anonymous_tracks(a, first) == anonymous_tracks(b, second);
}

std::optional<Uuid> SwatchTransfer::target_of(const Uuid& source) const {
  for (const auto& [from, to] : mapped) if (from == source) return to;
  return std::nullopt;
}

SwatchTransfer transfer_swatches(const Document& source, Document& target, std::vector<Uuid> ids,
                                 std::string_view source_label, std::string_view library) {
  SwatchTransfer result;
  if (ids.empty())
    for (const auto& swatch : source.swatches.swatches().swatches) ids.push_back(swatch.id);
  // Color swatches linked from gradient stops come first so links can be remapped.
  std::vector<Uuid> order;
  for (const auto& id : ids) {
    for (const auto& link : stop_links(source, id))
      if (std::ranges::find(order, link.swatch) == order.end()) order.push_back(link.swatch);
    if (std::ranges::find(order, id) == order.end()) order.push_back(id);
  }
  for (const auto& id : order) {
    const auto* swatch = source.swatches.find_swatch(id);
    if (!swatch) continue;
    const auto collision = swatch_collision_name(target, swatch->name, source_label);
    auto reused = find_named_identical(source, *swatch, target, swatch->name);
    if (!reused) {
      const auto base = std::string(swatch->name) + " (" + std::string(source_label.empty() ? "Pasted" : source_label) + ")";
      reused = find_named_identical(source, *swatch, target, base);
    }
    if (reused) {
      result.mapped.emplace_back(id, *reused);
      ++result.reused;
      const auto* existing = target.swatches.find_swatch(*reused);
      if (!library.empty() && existing && !existing->source)
        (void)target.swatches.set_swatch_source(*reused, SwatchLibrarySource{std::string(library), id});
      continue;
    }
    auto copy = *swatch;
    copy.id = make_uuid_v7();
    if (name_taken(target, copy.name)) { copy.name = collision; ++result.renamed; }
    copy.group = target_group(source, swatch->group, target);
    if (!library.empty()) copy.source = SwatchLibrarySource{std::string(library), id};
    const auto created = target.swatches.create_swatch(copy);
    if (created.empty()) continue;
    for (const auto& track : swatch_tracks(source, id))
      (void)target.paste_animation_track(track, {created, track.property});
    for (const auto& link : stop_links(source, id))
      if (const auto mapped = result.target_of(link.swatch))
        (void)target.swatches.link_swatch(*mapped, {{created, link.target.property}});
    result.mapped.emplace_back(id, created);
    ++result.created;
  }
  return result;
}

std::string swatch_transfer_summary(const SwatchTransfer& transfer) {
  std::string text = std::to_string(transfer.created) + " swatch" + (transfer.created == 1 ? "" : "es") + " added";
  if (transfer.reused) text += " · " + std::to_string(transfer.reused) + " identical reused";
  if (transfer.renamed) text += " · " + std::to_string(transfer.renamed) + " renamed on name collision";
  return text;
}

std::vector<std::filesystem::path> swatch_library_files(const std::filesystem::path& directory) {
  std::vector<std::filesystem::path> files;
  std::error_code error;
  for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    if (it->is_regular_file(error) && it->path().extension() == kSwatchLibraryExtension) files.push_back(it->path());
  std::ranges::sort(files);
  return files;
}

std::string swatch_library_name(const std::filesystem::path& file) {
  const auto stem = file.stem().u8string();
  return {stem.begin(), stem.end()};
}

ActionResult read_swatch_library(const std::filesystem::path& file, Document& library) {
  std::error_code error;
  if (!std::filesystem::exists(file, error)) { library = Document::make_new(); return {true, {}}; }
  return DocumentCodec::read(file, library);
}

ActionResult write_swatch_library(const std::filesystem::path& file, const Document& library) {
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  if (error) return {false, file.parent_path().string() + ": " + error.message()};
  return DocumentCodec::write_atomic(file, library);
}

bool SwatchLibraryEntry::same_state(const SwatchLibraryEntry& other) const {
  return id == other.id && swatch == other.swatch && tracks == other.tracks && links == other.links;
}

SwatchLibraryEntry swatch_library_entry(const Document& library, const Uuid& id) {
  SwatchLibraryEntry entry;
  entry.id = id;
  const auto& swatches = library.swatches.swatches().swatches;
  const auto found = std::ranges::find(swatches, id, &SwatchIntent::id);
  if (found == swatches.end()) return entry;
  entry.swatch = *found;
  entry.index = static_cast<std::size_t>(found - swatches.begin());
  if (const auto* group = library.swatches.find_swatch_group(found->group)) entry.group = *group;
  entry.tracks = swatch_tracks(library, id);
  entry.links = stop_links(library, id);
  for (const auto& link : library.swatches.swatches().links)
    if (link.swatch == id) entry.incoming.push_back(link);
  return entry;
}

std::optional<std::vector<SwatchLibraryEntry>> restore_swatch_library_entries(
    Document& library, const std::vector<SwatchLibraryEntry>& entries) {
  // Only entries absent from their recorded state are deleted: deleting a present
  // swatch would unlink every other swatch's stop that links to it.
  for (const auto& entry : entries)
    if (!entry.swatch && library.swatches.find_swatch(entry.id) && !library.swatches.delete_swatches({entry.id}))
      return std::nullopt;
  std::vector<bool> recreated(entries.size(), false);
  for (std::size_t at = 0; at < entries.size(); ++at) {
    const auto& entry = entries[at];
    if (!entry.swatch) continue;
    auto swatch = *entry.swatch;
    if (entry.group && !library.swatches.find_swatch_group(entry.group->id)) {
      const auto& groups = library.swatches.swatches().groups;
      const auto named = std::ranges::find(groups, entry.group->name, &SwatchGroupIntent::name);
      swatch.group = named != groups.end() ? named->id : library.swatches.create_swatch_group(entry.group->name);
    }
    if (library.swatches.find_swatch(swatch.id)) {
      // In place: its own tracks and outgoing stop links are replaced below.
      auto& state = library.swatches.mutable_swatches();
      *std::ranges::find(state.swatches, swatch.id, &SwatchIntent::id) = swatch;
      std::erase_if(state.links, [&](const SwatchLink& link) { return link.target.owner == swatch.id; });
      std::erase_if(library.mutable_animation_tracks(), [&](const AnimationTrack& track) {
        return track.owner == swatch.id;
      });
    } else {
      if (library.swatches.create_swatch(swatch).empty()) return std::nullopt;
      recreated[at] = true;
    }
    // Restore the stored position within the swatch's group.
    std::size_t position = 0;
    for (std::size_t index = 0; index < entry.index && index < library.swatches.swatches().swatches.size(); ++index)
      if (library.swatches.swatches().swatches[index].group == swatch.group) ++position;
    (void)library.swatches.move_swatch(swatch.id, swatch.group, position);
    for (const auto& track : entry.tracks) (void)library.paste_animation_track(track, {swatch.id, track.property});
  }
  // Links last, once every restored swatch exists. Recorded incoming links are
  // restored only onto targets nothing newer has linked.
  for (std::size_t at = 0; at < entries.size(); ++at) {
    const auto& entry = entries[at];
    if (!entry.swatch) continue;
    for (const auto& link : entry.links) (void)library.swatches.link_swatch(link.swatch, {link.target});
    if (!recreated[at]) continue;
    for (const auto& link : entry.incoming)
      if (library.swatches.find_swatch(link.target.owner) && !swatch_link(library, link.target))
        (void)library.swatches.link_swatch(entry.id, {link.target});
  }
  library.swatches.refresh_gradient_link_values();
  std::vector<SwatchLibraryEntry> restored;
  for (const auto& entry : entries) restored.push_back(swatch_library_entry(library, entry.id));
  return restored;
}

}  // namespace vecto::core
