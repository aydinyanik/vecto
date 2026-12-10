#include "vecto/core/fx_bake.hpp"
#include "dependency_index.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_change_log.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/node_graph.hpp"
#include "../document/serialization_json_value.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <unordered_map>
#include <string_view>
#include <unordered_set>
#include <variant>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
#include "../document/serialization_json.hpp"

// Bumped whenever a stored frame's meaning changes (raster convention, capture path).
constexpr std::uint64_t bake_format_version = 1;

// One element of a top-level array in the encoded document: its text and identity.
struct Element final {
  std::string array;
  std::string_view text;
  std::string id, owner;
};

// Exact span scanner over the encoder's JSON; no tree for the whole document.
class Scanner final {
 public:
  explicit Scanner(std::string_view text) : text_(text) {}
  bool scan(std::vector<Element>& elements, std::map<std::string, std::string_view, std::less<>>& members) {
    space();
    if (!take('{')) return false;
    for (;;) {
      space();
      if (take('}')) return true;
      std::string key;
      if (!string(key)) return false;
      space();
      if (!take(':')) return false;
      space();
      const auto start = at_;
      if (peek() == '[') {
        ++at_;
        for (;;) {
          space();
          if (take(']')) break;
          const auto element = at_;
          std::string id, owner;
          if (peek() == '{' ? !object_identity(id, owner) : !skip()) return false;
          if (text_[element] == '{')
            elements.push_back({key, text_.substr(element, at_ - element), std::move(id), std::move(owner)});
          space();
          if (!take(',') && peek() != ']') return false;
        }
      } else if (!skip()) return false;
      members[key] = text_.substr(start, at_ - start);
      space();
      if (!take(',') && peek() != '}') return false;
    }
  }

 private:
  char peek() const noexcept { return at_ < text_.size() ? text_[at_] : '\0'; }
  bool take(char c) noexcept { if (peek() != c) return false; ++at_; return true; }
  void space() noexcept { while (at_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[at_]))) ++at_; }
  bool string(std::string& out) {
    if (!take('"')) return false;
    while (at_ < text_.size() && text_[at_] != '"') {
      if (text_[at_] == '\\') { if (++at_ >= text_.size()) return false; }
      out.push_back(text_[at_++]);
    }
    return take('"');
  }
  bool skip() {
    std::string ignored;
    switch (peek()) {
      case '"': return string(ignored);
      case '{': case '[': {
        const char close = peek() == '{' ? '}' : ']';
        ++at_;
        for (;;) {
          space();
          if (take(close)) return true;
          if (close == '}') { if (!string(ignored)) return false; space(); if (!take(':')) return false; space(); }
          if (!skip()) return false;
          space();
          if (!take(',') && peek() != close) return false;
        }
      }
      default:
        while (at_ < text_.size() && text_[at_] != ',' && text_[at_] != '}' && text_[at_] != ']' &&
               !std::isspace(static_cast<unsigned char>(text_[at_]))) ++at_;
        return true;
    }
  }
  // An element object: its own "id"/"owner" strings, nested values skipped.
  bool object_identity(std::string& id, std::string& owner) {
    ++at_;
    for (;;) {
      space();
      if (take('}')) return true;
      std::string key;
      if (!string(key)) return false;
      space();
      if (!take(':')) return false;
      space();
      if ((key == "id" || key == "owner") && peek() == '"') {
        if (!string(key == "id" ? id : owner)) return false;
      } else if (!skip()) return false;
      space();
      if (!take(',') && peek() != '}') return false;
    }
  }
  std::string_view text_;
  std::size_t at_{};
};

void hash_json(ContentHasher& hash, const Json& value) {
  hash << static_cast<std::uint64_t>(value.kind);
  switch (value.kind) {
    case Json::Kind::null: break;
    case Json::Kind::boolean: hash << value.boolean; break;
    case Json::Kind::number: hash << value.number; break;
    case Json::Kind::string: hash << value.string; break;
    case Json::Kind::array:
      hash << value.array.size();
      for (const auto& item : value.array) hash_json(hash, item);
      break;
    case Json::Kind::object:
      hash << value.object.size();
      for (const auto& [key, item] : value.object) { hash << key; hash_json(hash, item); }
      break;
  }
}
void collect_uuids(const Json& value, std::vector<std::string>& out, bool top) {
  if (value.kind == Json::Kind::string) { if (is_uuid_v7(value.string)) out.push_back(value.string); return; }
  for (const auto& item : value.array) collect_uuids(item, out, false);
  for (const auto& [key, item] : value.object)
    if (!(top && (key == "parent" || key == "id"))) collect_uuids(item, out, false);
}

// FX whose result does not depend on where the owner sits in the document: moving
// or scaling the owner keeps their bake. Anything else (radii in document units,
// Fields, world-space mapping, references) bakes the owner's placement too.
bool placement_free(const EffectEntry& effect) noexcept {
  if (!effect.fields.empty()) return false;
  switch (effect.type) {
    case EffectType::video_denoise: case EffectType::deflicker: case EffectType::compression_cleanup: case EffectType::hue_saturation_luminance:
    case EffectType::brightness_contrast_gamma: case EffectType::levels: case EffectType::curves: case EffectType::hsv_curves:
    case EffectType::posterize: case EffectType::threshold: case EffectType::invert_colors: case EffectType::channel_shuffle: case EffectType::unmultiply:
    case EffectType::temperature_tint: case EffectType::fx_baker: case EffectType::ocio_color_space: case EffectType::ocio_file:
    case EffectType::ocio_look: case EffectType::ocio_display: case EffectType::ocio_cdl: return true;
    default: return false;
  }
}

struct Upstream final {
  const StyleDefinitionIntent* definition{};  // the Baker's
  std::vector<const EffectEntry*> effects;    // every entry feeding the Baker
  std::unordered_set<std::string> kept;       // their ids, in the Baker's definition
  // A Baker inside an FX Graph (docs/features/fx-graph.md, section 17): the graph and the
  // nodes it keeps (what reaches the Baker, the Input node and value nodes).
  std::optional<Uuid> container;
  std::unordered_set<std::string> graph_nodes;
};
// The graph nodes whose images reach `baker`, the Input node and every value node.
std::unordered_set<std::string> graph_upstream(const NodeGraphTag& graph, const Uuid& baker) {
  std::unordered_set<std::string> result;
  for (const auto& node : graph.nodes)
    if (node.kind == PropertyGraphNodeKind::fx_input || !fx_graph_node_kind(node.kind)) result.insert(node.id.text());
  std::vector<Uuid> pending{baker};
  std::unordered_set<std::string> seen;
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    if (!seen.insert(id.text()).second) continue;
    const auto found = std::ranges::find(graph.nodes, id, &PropertyGraphNode::id);
    if (found == graph.nodes.end()) continue;
    if (id != baker) result.insert(id.text());
    for (std::size_t port = 0; port < std::min(found->inputs.size(), kFxGraphMaxInputs); ++port)
      if (found->inputs[port]) pending.push_back(*found->inputs[port]);
  }
  return result;
}
std::optional<Upstream> upstream_of(const Document& document, const Uuid& owner, const Uuid& baker) {
  const auto* appearance = document.appearance.appearance_of(owner);
  if (!appearance) return std::nullopt;
  Upstream result;
  for (const auto& tag_id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(tag_id);
    const auto* definition = tag && tag->enabled ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    const auto found = std::ranges::find(definition->effects, baker, &EffectEntry::id);
    if (found == definition->effects.end()) {
      for (const auto& effect : definition->effects) result.effects.push_back(&effect);
      continue;
    }
    if (found->type != EffectType::fx_baker) return std::nullopt;
    result.definition = definition;
    const auto* container = fx_graph_container_of(definition->effects, *found);
    if (found->group && !container) return std::nullopt;
    const auto stop = container ? container->id : baker;
    for (const auto& effect : definition->effects) {
      if (effect.id == stop) break;
      result.effects.push_back(&effect);
      result.kept.insert(effect.id.text());
    }
    if (!container) return result;
    result.container = container->id;
    result.graph_nodes = graph_upstream(*container->graph, baker);
    result.effects.push_back(container);
    result.kept.insert(container->id.text());
    for (const auto& effect : definition->effects) {
      const bool member = fx_graph_member(effect, container->id) && result.graph_nodes.contains(effect.id.text());
      const bool mask = effect.type == EffectType::mask && effect.mask_target &&
          result.graph_nodes.contains(effect.mask_target->text());
      if (!member && !mask) continue;
      result.effects.push_back(&effect);
      result.kept.insert(effect.id.text());
    }
    return result;
  }
  return std::nullopt;
}

struct Static final {
  std::uint64_t revision{};
  ContentFingerprint digest;
  std::unordered_set<Uuid> closure;   // nodes and definitions whose edits invalidate
  Uuid definition;                     // the Baker's Style definition
  std::vector<std::string> downstream; // "effect.<id>." prefixes of entries at/after the Baker
};

std::optional<Static> compute(const Document& document, const Uuid& owner, const Uuid& baker) {
  const auto upstream = upstream_of(document, owner, baker);
  if (!upstream) return std::nullopt;
  Static result;
  result.revision = document.mutation_revision();
  result.definition = upstream->definition->id;
  for (const auto& effect : upstream->definition->effects)
    if (!upstream->kept.contains(effect.id.text())) result.downstream.push_back("effect." + effect.id.text() + ".");
  const bool placement = !std::ranges::all_of(upstream->effects, [](const EffectEntry* e) { return placement_free(*e); });
  std::string encoded;
  try { encoded = DocumentCodec::encode(document); } catch (const std::exception&) { return std::nullopt; }
  std::vector<Element> elements;
  std::map<std::string, std::string_view, std::less<>> members;
  if (!Scanner(encoded).scan(elements, members)) return std::nullopt;
  std::unordered_map<std::string, std::vector<std::size_t>> by_id, by_owner;
  for (std::size_t i = 0; i < elements.size(); ++i) {
    const auto& element = elements[i];
    if (element.array == "animation_tracks" || element.array == "artboards") continue;
    if (!element.id.empty()) by_id[element.id].push_back(i);
    if (!element.owner.empty()) by_owner[element.owner].push_back(i);
  }
  // Each element as the bake sees it: no locks, the owner's placement only when it
  // matters, and the Baker's definition only up to the Baker (so references of FX
  // below it never join the closure).
  std::map<std::size_t, Json> filtered;
  const auto parse = [&](std::size_t index) -> const Json* {
    if (const auto done = filtered.find(index); done != filtered.end()) return &done->second;
    const auto& element = elements[index];
    Json parsed; std::string error;
    if (!JsonParser(element.text).parse(parsed, error)) return nullptr;
    parsed.object.erase("locks");
    if (const auto properties = parsed.object.find("properties");
        element.id == owner.text() && !placement && properties != parsed.object.end())
      std::erase_if(properties->second.object, [](const auto& entry) { return entry.first.starts_with("transform"); });
    if (const auto effects = parsed.object.find("effects");
        element.id == result.definition.text() && effects != parsed.object.end()) {
      // Only the entries feeding the Baker: editing FX below it keeps the bake.
      auto& list = effects->second.array;
      std::erase_if(list, [&](const Json& effect) {
        const auto* effect_id = effect.member("id");
        return !effect_id || !upstream->kept.contains(effect_id->string);
      });
      // Inside an FX Graph, only the nodes reaching the Baker, without their layout.
      for (auto& effect : list) {
        const auto* effect_id = effect.member("id");
        if (!upstream->container || !effect_id || effect_id->string != upstream->container->text()) continue;
        const auto graphs = effect.object.find("fx_graph");
        if (graphs == effect.object.end()) continue;
        auto strip = [&](Json& graph) {
          const auto nodes = graph.object.find("nodes");
          if (nodes == graph.object.end()) return;
          std::erase_if(nodes->second.array, [&](const Json& node) {
            const auto* node_id = node.member("id");
            return !node_id || !upstream->graph_nodes.contains(node_id->string);
          });
          for (auto& node : nodes->second.array) {
            node.object.erase("x");
            node.object.erase("y");
          }
        };
        if (graphs->second.array.empty()) strip(graphs->second);
        for (auto& graph : graphs->second.array) strip(graph);
      }
    }
    return &(filtered[index] = std::move(parsed));
  };
  // Closure: the owner, everything its elements reference (children, Style tags and
  // definitions, sources, Fields, graphs), transitively; never the parent chain.
  std::vector<std::string> queue{owner.text()};
  std::unordered_set<std::string> seen{owner.text()};
  std::set<std::size_t> included;
  const auto enqueue = [&](const std::string& id) { if (seen.insert(id).second) queue.push_back(id); };
  for (std::size_t next = 0; next < queue.size(); ++next) {
    const auto id = queue[next];  // a copy: enqueue grows the queue
    for (const auto* lists : {&by_id, &by_owner}) {
      const auto found = lists->find(id);
      if (found == lists->end()) continue;
      for (const auto index : found->second) {
        if (!included.insert(index).second) continue;
        const auto* parsed = parse(index);
        if (!parsed) return std::nullopt;
        std::vector<std::string> references;
        collect_uuids(*parsed, references, true);
        for (const auto& reference : references) enqueue(reference);
      }
    }
    // Declared evaluation dependencies (name-pattern rows, keyed references) feed it too.
    const Uuid node{id};
    if (document.contains_node(node))
      for (const auto& dependency : node_dependencies(document, node)) enqueue(dependency.text());
  }
  for (const auto& id : seen) result.closure.insert(Uuid{id});
  ContentHasher hash;
  hash << "fx-bake" << bake_format_version << baker.text();
  for (const auto* key : {"color_policy", "color_config_sha256"})
    if (const auto found = members.find(key); found != members.end()) hash << key << found->second;
  if (const auto* board = document.owning_artboard(owner)) hash << board->timeline.fps << board->id.text();
  for (const auto index : included) {
    const auto& element = elements[index];
    const auto& parsed = filtered[index];
    hash << element.array;
    hash_json(hash, parsed);
  }
  // Referenced nodes also read their ancestors' placement. Stop at the owner:
  // its own parent chain is needed only for placement-dependent effects.
  std::set<std::string> placement_parents;
  const auto add_parents = [&](const Uuid& source) {
    for (auto parent = document.parent_of(source); parent && *parent != owner;
         parent = document.parent_of(*parent)) {
      placement_parents.insert(parent->text());
    }
  };
  for (const auto& id : seen) {
    if (id != owner.text()) add_parents(Uuid{id});
  }
  if (placement) add_parents(owner);
  for (const auto& parent : placement_parents) {
    result.closure.insert(Uuid{parent});
    const auto found = by_id.find(parent);
    if (found == by_id.end()) continue;
    for (const auto index : found->second) {
      Json parsed; std::string error;
      if (!JsonParser(elements[index].text).parse(parsed, error)) return std::nullopt;
      const auto* properties = parsed.member("properties");
      hash << "parent";
      if (properties) hash_json(hash, *properties);
    }
  }
  result.digest = hash.finish();
  return result;
}

void hash_value(ContentHasher& hash, const AnimationValue& value) {
  hash << value.index();
  std::visit([&](const auto& v) {
    using T = std::decay_t<decltype(v)>;
    if constexpr (std::is_same_v<T, Color>) hash << v.red << v.green << v.blue << v.alpha << v.space << v.black << v.ink.text();
    else hash << v;
  }, value);
}

struct Memo final {
  std::mutex mutex;
  std::map<FxBakeAddress, std::vector<Static>> entries;  // newest last, a few revisions each
};
Memo& memo() { static Memo value; return value; }
// Called with the memo mutex held. Returned Static values own their data.
std::vector<Static>& revisions(Memo& cache, const FxBakeAddress& key) {
  if (const auto found = cache.entries.find(key); found != cache.entries.end()) {
    return found->second;
  }
  constexpr std::size_t maximum_addresses = 64;
  if (cache.entries.size() >= maximum_addresses) cache.entries.erase(cache.entries.begin());
  return cache.entries.try_emplace(key).first->second;
}

// The static part for this document revision: reused while edits since a known
// revision touched nothing in the closure.
std::optional<Static> static_part(const Document& document, const Uuid& owner, const Uuid& baker) {
  const FxBakeAddress key{document.id(), owner, baker};
  const auto revision = document.mutation_revision();
  {
    std::lock_guard lock(memo().mutex);
    auto& list = revisions(memo(), key);
    for (auto& entry : list) if (entry.revision == revision) return entry;
    for (auto it = list.rbegin(); it != list.rend(); ++it) {
      if (it->revision > revision) continue;
      const auto changes = document.changes_since(it->revision);
      if (!changes || changes->unattributed ||
          std::ranges::any_of(changes->nodes, [&](const Uuid& id) { return it->closure.contains(id); })) continue;
      auto reused = *it;
      reused.revision = revision;
      list.push_back(reused);
      if (list.size() > 4) list.erase(list.begin());
      return reused;
    }
  }
  auto computed = compute(document, owner, baker);
  if (!computed) return std::nullopt;
  std::lock_guard lock(memo().mutex);
  auto& list = revisions(memo(), key);
  list.push_back(*computed);
  if (list.size() > 4) list.erase(list.begin());
  return computed;
}

thread_local const FxBakeFingerprintTable* active_table{};
thread_local bool active_scope{};
} // namespace

std::optional<ContentFingerprint> fx_bake_fingerprint(const Document& document, const Uuid& owner,
                                                      const Uuid& baker, std::int64_t frame) {
  const auto part = static_part(document, owner, baker);
  if (!part) return std::nullopt;
  ContentHasher hash;
  hash << part->digest << frame;
  for (const auto& track : document.composed_read_animation_tracks()) {
    if (!track.enabled || !part->closure.contains(track.owner)) continue;
    if (track.owner == part->definition &&
        std::ranges::any_of(part->downstream, [&](const std::string& prefix) { return track.property.starts_with(prefix); }))
      continue;
    hash << track.owner.text() << track.property;
    if (const auto value = sample_track(track, static_cast<double>(frame))) hash_value(hash, *value);
  }
  return hash.finish();
}

FxBakeFingerprintScope::FxBakeFingerprintScope(std::shared_ptr<const FxBakeFingerprintTable> table) noexcept
    : table_(std::move(table)), previous_table_(active_table), previous_scoped_(active_scope) {
  active_table = table_.get();
  active_scope = true;
}
FxBakeFingerprintScope::~FxBakeFingerprintScope() {
  active_table = previous_table_;
  active_scope = previous_scoped_;
}
const FxBakeFingerprintTable* FxBakeFingerprintScope::active() noexcept { return active_table; }
bool FxBakeFingerprintScope::scoped() noexcept { return active_scope; }
} // namespace vecto::core
