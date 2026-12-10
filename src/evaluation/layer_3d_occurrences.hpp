#pragma once
#include "vecto/core/evaluated_occurrence.hpp"

#include <span>

namespace vecto::core {
class Layer3DPublicationBuilder;
struct DrawItem;
class DrawItemRuns;
void apply_occurrence_composite_scope(const Document&, Uuid node, DrawItemRuns&, bool independent_highlight,
    std::optional<Rect> clip, AffineTransform node_matrix);
[[nodiscard]] std::optional<SpatialMatrix> evaluated_item_placement(const Document&, const DrawItem&);
[[nodiscard]] bool evaluated_item_spatial(const Document&, const DrawItem&);
void remap_occurrence_items(EvaluatedOccurrences&, std::span<const std::optional<std::size_t>>);
void remap_evaluated_occurrences(EvaluatedOccurrences&, const Layer3DSceneRemap&);
// Complete one actually evaluated branch, including zero-item roles.
void complete_node_occurrences(EvaluatedOccurrences&, const Document&, Uuid node, Uuid artboard,
    AffineTransform node_matrix, std::size_t item_count, bool visible);
void translate_evaluated_occurrences(EvaluatedOccurrences&, const SpatialMatrix&);
// The spatial world a cached branch keeps when its occurrences place 3D roles
// (participants or 3D Layers); nullopt for a branch with no 3D placement.
[[nodiscard]] std::optional<SpatialMatrix> cached_occurrence_world(const EvaluatedOccurrences&, const Document&,
    Uuid node);
// A cached branch's 3D placements follow its parent only by the flat `shift` (identity
// when unmoved). True when the node's spatial world moved by exactly that shift, so the
// cached placements stay valid; a depth or 3D rotation change needs a re-evaluation.
[[nodiscard]] bool cached_occurrence_world_follows(const std::optional<SpatialMatrix>& cached,
    const Document&, Uuid node, const SpatialMatrix& shift);
void reference_evaluated_occurrences(EvaluatedOccurrences&, const Document&, Uuid instance, Uuid source, Uuid artboard);
void append_occurrence_items(EvaluatedOccurrences&, std::size_t count);
// Join branch-local item/scope references, retaining explicit event order. Source
// context and artboard-local placement never change when publication arrays move.
void append_evaluated_occurrences(EvaluatedOccurrences&, std::span<const EvaluatedOccurrence>,
    std::size_t item_offset, std::size_t scope_offset);
void expand_evaluated_occurrences(EvaluatedOccurrences&, const OccurrenceExpansion&,
    Uuid artboard, const SpatialMatrix& artboard_from_source);
void publish_evaluated_occurrences(Layer3DPublicationBuilder&, std::span<const EvaluatedOccurrence>);
}  // namespace vecto::core
