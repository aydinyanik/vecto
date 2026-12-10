#include "vecto/core/unrendered_objects.hpp"

#include "vecto/core/attachment.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_change_log.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_reads_slot.hpp"
#include "vecto/core/null_display.hpp"
#include "vecto/core/selection_object.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <span>
#include <ostream>
#include <streambuf>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace vecto::core {

// Every uuid the records of a document name, besides their own ids, node and artboard
// hierarchy links and track owners, scanned from its encoding. It is current at `revision`
// except for the records of `dirty` objects, edited since and possibly naming others.
struct NodeReads final {
  Uuid document;
  std::uint64_t revision{};
  std::shared_ptr<const std::unordered_set<Uuid>> reads;
  // The owners of appearance records: an object's own paint. It counts as a reader of a Null
  // or helper (an effect on one may draw without input), not of artwork a Null holds.
  std::shared_ptr<const std::unordered_set<Uuid>> painted;
  std::vector<Uuid> dirty;
};

namespace {

// A plain Null without the container features plain_null leaves to its callers.
bool bare_null(const GroupIntent& group) noexcept {
  return plain_null(group) && !group.live_paint && group.layout_fields.empty() && group.node_graphs.empty();
}

bool bare_role(const GroupIntent& group, Particle3DRole role) {
  if (!group.particles_3d || group.particles_3d->role != role) return false;
  auto plain = group;
  plain.particles_3d.reset();
  return bare_null(plain);
}

// A Null or a Bone without a role of its own: it draws nothing, whatever it holds.
bool bare_holder(const GroupIntent& group) noexcept {
  if (!group.bone) return bare_null(group);
  auto plain = group;
  plain.bone.reset();
  return bare_null(plain);
}

// No tag or side record moves it, moves others or makes it a participant.
bool untagged(const Document& document, const Uuid& id) noexcept {
  return !document.object_constraints.find(id) && !document.physics.rigid_body(id) && !document.physics.rope(id) &&
      !document.physics.fluid(id) && !document.motion_tracking.find(id) && !document.layers_3d.find(id) &&
      !document.solids.solid(id) && !document.planes.plane(id) && !document.area_lights.area_light(id) &&
      !document.rig_mapping(id) && std::ranges::none_of(document.attachments.attachment_tags(),
          [&](const AttachmentTag& tag) { return tag.owner == id; });
}

bool uuid_text(const std::string& text) noexcept {
  for (std::size_t i = 0; i < text.size(); ++i)
    if ((i == 8 || i == 13 || i == 18 || i == 23) != (text[i] == '-')) return false;
  return true;
}

// Collects the uuids of an encoding. A record's own id, a node's parent and children, an
// artboard's children and a track's owner are not reads; every other mention is (a reference,
// a tag's owner, a property address naming it).
class ReadScanner final : public std::streambuf {
 public:
  std::unordered_set<Uuid> reads;
  std::unordered_set<Uuid> painted;  // owners of appearance records

 protected:
  std::streamsize xsputn(const char* text, std::streamsize count) override {
    for (std::streamsize i = 0; i < count; ++i) feed(text[i]);
    return count;
  }
  int_type overflow(int_type value) override {
    if (!traits_type::eq_int_type(value, traits_type::eof())) feed(traits_type::to_char_type(value));
    return traits_type::not_eof(value);
  }

 private:
  struct Frame final { bool object{}, key_next{}; std::string key; };
  std::vector<Frame> frames_;  // root object, section, record, ...
  bool string_{}, escape_{}, key_{};
  std::string key_text_, window_;  // the key being read; a string's trailing [0-9a-f-] run

  void feed(char c) {
    if (string_) return string_char(c);
    switch (c) {
      case '"':
        string_ = true; key_ = !frames_.empty() && frames_.back().object && frames_.back().key_next;
        key_text_.clear(); window_.clear(); break;
      case '{': frames_.push_back({true, true, {}}); break;
      case '[': frames_.push_back({false, false, {}}); break;
      case '}': case ']': if (!frames_.empty()) frames_.pop_back(); break;
      case ':': if (!frames_.empty() && frames_.back().object) frames_.back().key_next = false; break;
      case ',': if (!frames_.empty() && frames_.back().object) frames_.back().key_next = true; break;
      default: break;
    }
  }
  void string_char(char c) {
    if (escape_) { escape_ = false; window_.clear(); return; }
    if (c == '\\') { escape_ = true; window_.clear(); return; }
    if (c == '"') {
      string_ = false;
      if (key_ && !frames_.empty()) frames_.back().key = std::move(key_text_);
      return;
    }
    if (key_ && key_text_.size() < 256) key_text_ += c;
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || c == '-') {
      if (window_.size() == 36) window_.erase(0, 1);
      window_ += c;
      if (window_.size() == 36 && uuid_text(window_) && read()) {
        if (record_link("appearances", "owner")) painted.insert(Uuid{window_});
        else reads.insert(Uuid{window_});
      }
    } else {
      window_.clear();
    }
  }
  bool read() const {
    if (key_) return true;
    auto at = frames_.size();
    while (at > 0 && !frames_[at - 1].object) --at;
    if (at == 0) return true;
    const auto& key = frames_[at - 1].key;
    if (key == "id" || key == "document_id") return false;
    if (at != 3 || frames_[1].object) return true;  // links only count on a section's records
    const auto& section = frames_[0].key;
    return !((section == "nodes" && (key == "children" || key == "parent")) ||
             (section == "artboards" && key == "children") || (section == "animation_tracks" && key == "owner"));
  }
  // The string being read is the value of `key` on a record of `section`.
  bool record_link(std::string_view section, std::string_view key) const {
    auto at = frames_.size();
    while (at > 0 && !frames_[at - 1].object) --at;
    return !key_ && at == 3 && !frames_[1].object && frames_[0].key == section && frames_[at - 1].key == key;
  }
};

// The object and the ancestors whose readers see its presence: Cloner and Instance sources,
// Masks and Fields read their targets' children too. A system's readers see its simulation.
// Empty when one publishes selection sets, which Input rows and Selection Set Fields match by
// name; an object publishing none is invisible to them.
std::vector<Uuid> reader_chain(const Document& document, const Uuid& id, UnrenderedObject placement) {
  std::vector<Uuid> chain;
  for (auto cursor = std::optional{id}; cursor; cursor = document.parent_of(*cursor)) {
    const auto* group = document.find_group(*cursor);
    if (placement == UnrenderedObject::particle_system && group && group->particles_3d &&
        group->particles_3d->role == Particle3DRole::system) break;
    if (!object_selection_sets(document, *cursor).empty()) return {};
    chain.push_back(*cursor);
  }
  return chain;
}

// Artwork that draws only while it is shown: shapes, paths, text, Instances and still images.
// Video, glTF scenes and splats carry audio, cameras and 3D bodies.
bool drawn_artwork(const Document& document, const Uuid& id) {
  if (document.find_primitive(id) || document.find_path(id) || document.find_text(id) || document.find_instance(id))
    return true;
  const auto* image = document.raster.find_image(id);
  return image && !image->video && !image->gltf && !image->splat;
}

// An object a holder may hold (holds_nothing_shown): a Null, a Bone or artwork, without a tag,
// a node graph or a visibility key that could show it or make it act while it is hidden.
// `holder` says whether it is a Null or Bone, which draws nothing whether shown or not.
bool held_object(const Document& document, const Uuid& id, bool& holder) {
  const auto* group = document.find_group(id);
  holder = group && bare_holder(*group) && !group->clip_children;
  if (!holder && !drawn_artwork(document, id)) return false;
  if (!untagged(document, id) || document.find_composed_read_animation_track(id, kNodeVisibility)) return false;
  const auto* object = document.object_of(id);
  return object && object->node_graphs.empty();
}

// A leaf Deformer or Generator beside the object or one of its ancestors acts on what they
// hold; Path Outline and Edge Highlight consume hidden input too.
bool beside_hierarchy_modifier(const Document& document, const Uuid& id) {
  for (auto cursor = std::optional{id}; cursor; cursor = document.parent_of(*cursor)) {
    const auto parent = document.parent_of(*cursor);
    const auto* board = document.owning_artboard(*cursor);
    const auto* siblings = parent ? document.children_of(*parent) : board ? &board->children : nullptr;
    if (!siblings) return true;
    if (std::ranges::any_of(*siblings, [&](const Uuid& sibling) {
          return sibling != *cursor && (document.find_bend(sibling) || document.find_generate_modifier(sibling));
        }))
      return true;
  }
  return false;
}

// Whether no frame draws anything below Null or Bone `holder`: it holds only Nulls, Bones and
// artwork that an object below the holder switches off (the nearest set visibility on the way
// up to the holder is Off). The holder's own visibility then shows or hides nothing.
bool holds_nothing_shown(const Document& document, const Uuid& holder) {
  const auto* group = document.find_group(holder);
  const auto* children = document.children_of(holder);
  if (!group || !bare_holder(*group) || group->clip_children || !children) return false;
  // Clips play their sources' keys, visibility among them, without a track on the object.
  if (!document.animation_clips().empty()) return false;
  struct Held final {
    Uuid id;
    bool parent_hidden{};
  };
  std::vector<Held> pending;
  for (const auto& child : *children) pending.push_back({child, false});
  while (!pending.empty()) {
    const Held held = pending.back();
    pending.pop_back();
    bool draws_nothing = false;
    if (!held_object(document, held.id, draws_nothing)) return false;
    const auto visibility = document.visibility_of(held.id).value_or(Visibility::on);
    const bool hidden = visibility == Visibility::inherit ? held.parent_hidden : visibility == Visibility::off;
    if (!draws_nothing && !hidden) return false;
    if (const auto* below = document.children_of(held.id))
      for (const auto& child : *below) pending.push_back({child, hidden});
  }
  return !beside_hierarchy_modifier(document, holder);
}

// The objects below the object, whose readers see them move too. Nullopt when one of them
// publishes selection sets (reader_chain).
std::optional<std::vector<Uuid>> held_artwork(const Document& document, const Uuid& id) {
  std::vector<Uuid> held;
  std::vector<Uuid> pending{id};
  while (!pending.empty()) {
    const Uuid node = pending.back();
    pending.pop_back();
    const auto* children = document.children_of(node);
    if (!children) continue;
    for (const auto& child : *children) {
      if (!object_selection_sets(document, child).empty()) return std::nullopt;
      held.push_back(child);
      pending.push_back(child);
    }
  }
  return held;
}

}  // namespace

struct NodeReadScan final {
  // Whether nothing reads `query` or the rest of `chain` (its ancestors). A scan holds while
  // every object edited since it (or dirty in it) is the query or one it found unread and
  // unrendered-shaped: their records name only what they read. It then moves on; the query
  // stays dirty when something reads it, as its record may now name others.
  // `held`: the hidden artwork below the query (held_artwork); its own paint does not read it.
  static bool unread(const Document& document, const Uuid& query, std::span<const Uuid> chain,
                     std::span<const Uuid> held) {
    const auto names = [](const NodeReads& scan, std::span<const Uuid> above, std::span<const Uuid> below) {
      return std::ranges::any_of(above, [&](const Uuid& id) { return scan.reads->contains(id) || scan.painted->contains(id); }) ||
          std::ranges::any_of(below, [&](const Uuid& id) { return scan.reads->contains(id); });
    };
    const auto named = [&](const NodeReads& scan) { return names(scan, chain, held); };
    if (const auto scan = document.node_reads_.get(); scan && scan->document == document.id()) {
      const auto changes = document.changes_since(scan->revision);
      const auto unread_object = [&](const Uuid& id) {
        // The shape of the object decides what its record can name, not its siblings.
        const auto placement = unrendered_placement(document, id, UnrenderedEdit::values);
        const auto chain = placement == UnrenderedObject::none ? std::vector<Uuid>{} : reader_chain(document, id, placement);
        const auto below = held_artwork(document, id);
        return !chain.empty() && below && !names(*scan, chain, *below);
      };
      const auto held = [&](const Uuid& id) { return id == query || unread_object(id); };
      if (changes && !changes->unattributed && std::ranges::all_of(changes->nodes, held) &&
          std::ranges::all_of(scan->dirty, held)) {
        const bool answer = !named(*scan);
        auto next = *scan;
        next.revision = document.mutation_revision();
        if ((!answer || !unread_object(query)) && std::ranges::find(next.dirty, query) == next.dirty.end() &&
            (std::ranges::find(changes->nodes, query) != changes->nodes.end()))
          next.dirty.push_back(query);
        if (next.revision != scan->revision || next.dirty.size() != scan->dirty.size())
          document.node_reads_.set(std::make_shared<NodeReads>(std::move(next)));
        return answer;
      }
    }
    ReadScanner scanner;
    std::ostream stream(&scanner);
    stream.exceptions(std::ios::badbit | std::ios::failbit);
    DocumentCodec::encode(stream, document);
    const auto scan = std::make_shared<NodeReads>(NodeReads{document.id(), document.mutation_revision(),
        std::make_shared<const std::unordered_set<Uuid>>(std::move(scanner.reads)),
        std::make_shared<const std::unordered_set<Uuid>>(std::move(scanner.painted)), {}});
    document.node_reads_.set(scan);
    return !named(*scan);
  }
};

UnrenderedObject unrendered_placement(const Document& document, const Uuid& id, UnrenderedEdit edit) noexcept {
  try {
    const auto* children = document.children_of(id);
    if (!children || !untagged(document, id)) return UnrenderedObject::none;
    // A Null or Bone may hold what no frame shows; only its own values are then free to change.
    if (!children->empty() && (edit != UnrenderedEdit::values || !holds_nothing_shown(document, id)))
      return UnrenderedObject::none;
    const auto* group = document.find_group(id);
    const bool helper = !group && (document.find_effector(id) || document.find_field(id));
    const bool null = group && bare_holder(*group);
    if (!helper && !null && !(group && bare_role(*group, Particle3DRole::condition))) return UnrenderedObject::none;
    // An FX Layer reaching a number of preceding siblings counts this one among them. It counts
    // by position alone, so only the object's presence and order matter to it, not its values.
    const auto parent = document.parent_of(id);
    const auto* board = document.owning_artboard(id);
    const auto* siblings = parent ? document.children_of(*parent) : board ? &board->children : nullptr;
    if (edit == UnrenderedEdit::placement && siblings && std::ranges::any_of(*siblings, [&](const Uuid& sibling) {
          const auto* layer = document.find_group(sibling);
          return layer && layer->filter_layer && layer->filter_layer_reach > 0;
        }))
      return UnrenderedObject::none;
    // Tags on the ancestors change the evaluated handle frame; inside a system nothing reads it.
    bool tagged = false, particles = false;
    for (auto cursor = document.parent_of(id); cursor; cursor = document.parent_of(*cursor)) {
      const auto* ancestor = document.find_group(*cursor);
      if (!ancestor) return UnrenderedObject::none;
      if (ancestor->particles_3d && ancestor->particles_3d->role == Particle3DRole::system)
        return helper ? UnrenderedObject::none : UnrenderedObject::particle_system;
      if (bare_role(*ancestor, Particle3DRole::condition) || bare_role(*ancestor, Particle3DRole::group)) particles = true;
      // A clipping parent clips by its first child, which a new Null can become.
      else if (!bare_holder(*ancestor) || ancestor->clip_children) return UnrenderedObject::none;
      tagged = tagged || !untagged(document, *cursor);
    }
    if (particles || tagged) return UnrenderedObject::none;
    return helper ? UnrenderedObject::helper : null ? UnrenderedObject::canvas : UnrenderedObject::none;
  } catch (...) {
    return UnrenderedObject::none;
  }
}

UnrenderedObject unrendered_object(const Document& document, const Uuid& id, UnrenderedEdit edit) noexcept {
  try {
    const auto placement = unrendered_placement(document, id, edit);
    if (placement == UnrenderedObject::none) return UnrenderedObject::none;
    // A Selection Object's readers read its members' subtrees; graphs name their absolute
    // targets, which the scan finds, or select children by name.
    const auto chain = reader_chain(document, id, placement);
    const auto held = held_artwork(document, id);
    const auto selected = [&](const Uuid& node) {
      return selection_object_member(document, node) || graph_child_name(document, document.name_of(node));
    };
    if (chain.empty() || !held || std::ranges::any_of(chain, selected) || std::ranges::any_of(*held, selected))
      return UnrenderedObject::none;
    return NodeReadScan::unread(document, id, chain, *held) ? placement : UnrenderedObject::none;
  } catch (...) {
    return UnrenderedObject::none;
  }
}

namespace {
template <class Visit> bool any_graph_node(const Document& document, Visit&& visit) {
  if (!document.has_node_graphs() && document.node_groups().empty()) return false;
  const auto in = [&](const NodeGraphTag& graph) { return std::ranges::any_of(graph.nodes, visit); };
  for (const auto& owner : graph_objects(document))
    if (std::ranges::any_of(document.object_of(owner)->node_graphs, in)) return true;
  return std::ranges::any_of(document.node_groups(), in);
}
}  // namespace

bool graph_child_name(const Document& document, std::string_view name) noexcept {
  try {
    return any_graph_node(document, [&](const PropertyGraphNode& node) {
      return !node.reference.absolute && std::ranges::find(node.reference.path, name) != node.reference.path.end();
    });
  } catch (...) {
    return true;
  }
}

bool graph_reads_object(const Document& document, const Uuid& id) noexcept {
  try {
    return graph_child_name(document, document.name_of(id)) ||
        any_graph_node(document, [&](const PropertyGraphNode& node) { return node.reference.target == id; });
  } catch (...) {
    return true;
  }
}

}  // namespace vecto::core
