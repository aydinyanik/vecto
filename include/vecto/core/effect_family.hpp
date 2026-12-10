#pragma once
// Effect family: the effect stacks of styles and style definitions (adding, grouping, ordering,
// enabling and editing effects).

#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::core {

class Document;
struct EffectEntry;
struct EffectProperties;
struct EffectSelection;
enum class EffectType : std::uint8_t;

// Document's effect family, reached as `document.effects`. It holds only a
// reference to its Document (see detail::DocumentFamilies).
class EffectFamily final {
public:
  explicit EffectFamily(Document& document) noexcept : document_(document) {}
  EffectFamily(const EffectFamily&) = delete;
  EffectFamily& operator=(const EffectFamily&) = delete;
  [[nodiscard]] const std::vector<EffectEntry> *
  effect_entries(const Uuid &style_or_definition) const noexcept;
  // The list holding `effect`: a Style's (as above), or the graph of object `owner` that holds
  // it as an FX node (graph_effects.hpp).
  [[nodiscard]] const std::vector<EffectEntry> *
  effect_entries(const Uuid &owner, const Uuid &effect) const noexcept;
  // Slice 006 canonical effect commands. `style_or_definition` may be a Style
  // tag or definition ID. For add only, a drawable owner ID atomically creates
  // an empty private Style tag immediately after its existing tags.
  // Group creation wraps selected entries in this stack. Menu additions can append
  // to the inferred parent while exact-index callers retain their insertion position.
  // No defaulted selection vector: MSVC needs EffectSelection complete for it here.
  [[nodiscard]] Uuid
  add_effect(const Uuid &style_or_definition, EffectType type,
             std::size_t index = static_cast<std::size_t>(-1));
  [[nodiscard]] Uuid
  add_effect(const Uuid &style_or_definition, EffectType type, std::size_t index,
             const std::vector<EffectSelection>& selection, bool append_to_group = false);
  [[nodiscard]] std::vector<Uuid>
  add_effects(const std::vector<Uuid> &styles_definitions_or_owners,
              EffectType type);
  [[nodiscard]] Uuid
  duplicate_effect(const Uuid &style_or_definition, const Uuid &effect,
                   std::size_t index = static_cast<std::size_t>(-1));
  // Copies an effect, its group/mask children and its animation into another
  // stack (appended at top level). Same-stack copies behave like duplicate.
  // `origin` reads the source stack and its animation from another document (a snapshot).
  [[nodiscard]] Uuid
  copy_effect(const Uuid &source_style_or_definition, const Uuid &effect,
              const Uuid &target_style_or_definition,
              std::size_t index = static_cast<std::size_t>(-1),
              const Document *origin = nullptr);
  // Moves effects into another stack, at top level and keeping their IDs: their
  // group children, the masks bound to them and their animation tracks go along.
  // Returns the effects now at the top level of that stack, empty when refused.
  [[nodiscard]] std::vector<Uuid>
  transfer_effects(const Uuid &source_style_or_definition,
                   const std::vector<Uuid> &effects,
                   const Uuid &target_style_or_definition);
  // Gives a renderable owner a new private Style without fills or strokes, and
  // returns its definition. Empty when the owner cannot take FX or is locked.
  [[nodiscard]] Uuid add_fx_style(const Uuid &owner);
  [[nodiscard]] bool delete_effect(const Uuid &style_or_definition,
                                   const Uuid &effect) noexcept;
  [[nodiscard]] bool ungroup_effect(const Uuid &style_or_definition,
                                    const Uuid &effect) noexcept;
  // Appends an empty Step as the FX Group's last child, so it takes the last turn.
  [[nodiscard]] Uuid add_fx_step(const Uuid &style_or_definition, const Uuid &group);
  // FX Graph (fx_graph.hpp): adds a filter or Merge node with its member entry, and
  // applies an edited graph (deleted nodes remove their members). Empty/false when refused.
  [[nodiscard]] Uuid add_fx_graph_node(const Uuid &style_or_definition, const Uuid &graph,
                                       EffectType type, Point position);
  [[nodiscard]] bool set_fx_graph(const Uuid &style_or_definition, const Uuid &graph,
                                  NodeGraphTag replacement);
  // An FX or Merge node with its member in object `owner`'s graph `graph`
  // (docs/features/procedural-materials.md, section 4.2). Empty when refused.
  [[nodiscard]] Uuid add_graph_fx_node(const Uuid &owner, const Uuid &graph, EffectType type,
                                       Point position);
  // Copies the filter, Merge and value `nodes` of an FX Graph in `source` (read from
  // `origin`, a snapshot such as the clipboard's) into FX Graph `graph` of `target`: each
  // member is copied with new ids and its animation; value nodes get new ids and, when
  // `source_graph` names the graph they came from, their animation. Inputs from copied nodes
  // follow the copies; inputs from nodes `graph` holds are kept; others are cleared. Input
  // and Output nodes are skipped. Returns the new node ids; empty when refused.
  [[nodiscard]] std::vector<Uuid> copy_fx_graph_nodes(const Document &origin, const Uuid &source,
                                                      const Uuid &target, const Uuid &graph,
                                                      std::span<const PropertyGraphNode> nodes,
                                                      const Uuid &source_graph = {});
  [[nodiscard]] bool move_effect(const Uuid &style_or_definition,
                                 const Uuid &effect,
                                 std::size_t index) noexcept;
  [[nodiscard]] bool set_effect_enabled(const Uuid &style_or_definition,
                                        const Uuid &effect,
                                        bool enabled) noexcept;
  [[nodiscard]] bool
  set_effect_properties(const std::vector<EffectSelection> &effects,
                        const EffectProperties &properties) noexcept;
  [[nodiscard]] std::vector<EffectEntry>* mutable_effect_entries(const Uuid& style_or_definition);

private:
  friend class Document;
  // Family code reaches its Document through doc(): const methods see a const Document, so reads never
  // detach shared copy-on-write stores.
  [[nodiscard]] Document& doc() noexcept { return document_; }
  [[nodiscard]] const Document& doc() const noexcept { return document_; }
  [[nodiscard]] Uuid add_effect_entry(const Uuid&, EffectType, std::size_t, bool append_to_group = false);
  Document& document_;
};

}  // namespace vecto::core
