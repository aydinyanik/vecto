#pragma once

#include "dependency_index.hpp"

namespace vecto::core {

// Whether an appearance reads other nodes: SDF gradient sources, style effects with
// Fields or source references (Mask, Surface Map, Slice, Path Blur, Transition), and
// Filter Layer or Transition groups. Their sources are bound over the whole scene, so
// the dependency index does not name them.
[[nodiscard]] bool appearance_reads_other_nodes(const Document& document);

// Adds to `changed` every Sampler effector whose sampled artwork the change reaches.
// A Sampler reads the processed appearance of everything before it on its artboard
// (RectangleEvaluator::sample_appearance), which the dependency index does not name:
// a change reaches it when a changed node, or a node that depends on one (`index`),
// is one of its ancestors, lies in an earlier branch, is an artboard or is in no
// artboard's hierarchy. A reached Sampler is a change in turn. Only valid while the
// change log names every changed node and the hierarchy is unchanged, and while no
// appearance reads other nodes.
void add_reached_samplers(const Document& document, const DependencyIndex& index, NodeSet& changed);

}  // namespace vecto::core
