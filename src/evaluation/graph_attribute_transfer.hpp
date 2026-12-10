#pragma once
#include "vecto/core/graph_geometry.hpp"

namespace vecto::core {
// Named-attribute transfer for native geometry operations, by provenance:
// - pointwise operations (deformers) with the source member's element structure,
//   or any operation that left the placed contour unchanged: every attribute and
//   point payload is kept;
// - new topology: Curve-domain attributes of the source contour are written at
//   each output contour (a single-contour source broadcasts; equal contour counts
//   map in order); Point-domain attributes are dropped;
// - no source member (merged or aggregated outputs): nothing is carried.
void transfer_graph_attributes(const GraphGeometry::Member& source, GraphGeometry::Member& output, bool pointwise);
// Applies transfer_graph_attributes to outputs that carry no attributes, matching
// each to the unique input member with the same index.
void transfer_graph_attributes_by_index(const GraphGeometry& input, GraphGeometry& output, bool pointwise);
}
