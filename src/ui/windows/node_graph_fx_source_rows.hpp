#pragma once
#include "node_graph_fx_rows.hpp"

#include "vecto/core/action_result.hpp"
#include "vecto/core/animation.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core {
struct EditorServices;
}

namespace vecto::ui::windows {
struct NodeGraphFxSetting;

// Source rows of FX node cards (procedural-materials.md MAT-010b): an FX's object source shown
// with the Object Properties card's picker (NodeGraphReferenceControls), and under it the line
// naming what the FX reads. Edits go through the inspector's command (set_effect_properties),
// so they are undoable and reach every selected node of the kind.

// The source row of `setting` for FX member `member` held under `owner`.
[[nodiscard]] NodeGraphFxRow node_graph_fx_source_row(const core::Document& document, const core::Uuid& owner,
                                                      const core::EffectEntry& member,
                                                      const NodeGraphFxSetting& setting);
// The source row `row` names in `rows`; null for other rows.
[[nodiscard]] const NodeGraphFxRow* node_graph_fx_source_of(const std::vector<NodeGraphFxRow>& rows,
                                                            std::string_view row);
// Sets source row `row` of the FX nodes `addresses` name (their "effect.<node>.<field>"
// properties) to `value`, or clears it, as one undoable edit.
[[nodiscard]] core::ActionResult node_graph_fx_set_source(core::EditorServices& editor,
                                                          const std::vector<core::AnimationPropertyAddress>& addresses,
                                                          std::string_view row, const std::optional<core::Uuid>& value);
}  // namespace vecto::ui::windows
