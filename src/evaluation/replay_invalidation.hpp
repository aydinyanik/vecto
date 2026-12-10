#pragma once

#include "vecto/core/document.hpp"
#include "dependency_index.hpp"
#include <cstdint>
#include <span>

namespace vecto::core {

// Whether authored edits after `revision` can change what a history replay of the generators
// `roots` (Trail) evaluated. An edit reaches a root when a changed node, or a node that depends on
// one (`index` over `sampled`, the evaluator's copy of `authored`), is the root, inside its subtree,
// one of its ancestors or an artboard. Every edit counts when a root's subtree or ancestors hold a
// physics participant, Halftone or (with Sampler effectors) a Cloner, when the document has node
// graphs, and when the log cannot name the change.
[[nodiscard]] bool replay_inputs_changed(const Document& authored, const Document& sampled,
                                         const DependencyIndex& index, std::uint64_t revision,
                                         std::span<const Uuid> roots);

}  // namespace vecto::core
