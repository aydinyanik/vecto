std::vector<core::AnimationPropertyAddress> effect_key_addresses(std::string_view field) const;
std::vector<core::PathGradientStopSelection> corresponding_stops(const core::Uuid& stop, bool path) const;
std::vector<core::AnimationPropertyAddress> stop_key_addresses(
    const core::Uuid& stop,std::string_view field,bool path) const;

std::vector<core::AppearanceEntrySelection> noise_entries(
    std::vector<core::AppearanceEntrySelection> entries,bool canonical) const;

void append_effects(const core::StyleDefinitionIntent& definition,
                    const core::Uuid& tag);
// Hidden rows for the FX nodes of object `owner`'s graphs (graph_effects.hpp): a selected
// node's row lets the inspector show that FX's card, as for an FX Graph member.
void append_graph_effects(const core::Uuid& owner);
// Row of FX member `index` of `graph` (object `owner`); selecting it selects the node.
void append_graph_effect_row(const core::Uuid& owner, const core::NodeGraphTag& graph, std::size_t index,
                             bool hidden);
// While a node of an image chain is selected in the node graph (graph_effects.hpp), this
// panel lists that chain instead of the object's stack: the head's fills when it is a
// Rasterize, then the FX that follow it. Node-graph content never lists in the object's
// own stack (owner, 2026-11-14). Returns the head {object, node}.
std::optional<core::EffectSelection> graph_list_head() const;
// The listed chain's Rasterize head as an appearance target: Add Fill/Stroke add to it.
std::optional<core::AppearanceTarget> rasterize_scope() const;
void append_graph_list(const core::EffectSelection& head);
// Selects graph FX node `node` (as clicking it in the graph does) after this event.
void select_graph_node(const core::EffectSelection& node);

std::optional<core::EffectSelection> selected_effect() const;

std::vector<core::EffectSelection> selected_effects(bool light_only = false, bool include_spectral = true) const;
