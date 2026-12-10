#pragma once
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/growth_field.hpp"
#include <memory>
#include <vector>

namespace vecto::core { struct EvaluatedScene; }

namespace vecto::core {
struct ImagePixels;

// Everything the arrival map depends on, captured at the Solve Frame. All coordinates
// are in "solve world": world space at that frame. Equal keys mean an identical map.
struct GrowthSolveInput final {
  ContentFingerprint key;
  std::vector<std::shared_ptr<const CanonicalPath>> regions;
  std::vector<std::shared_ptr<const CanonicalPath>> bridges;
  std::shared_ptr<const ImagePixels> image;
  // Sources read as they render: replayed on the GPU when the map is built. The key changes
  // whenever one of these changes, so a retained map never outlives its artwork.
  std::vector<std::shared_ptr<const EvaluatedScene>> source_scenes;
  AffineTransform image_to_world;  // Image rectangle (image_bounds) into solve world.
  Rect image_bounds;
  std::vector<Point> seeds;
  GrowthFieldSettings settings;
  Rect world_bounds;
};

// One FX parameter driven by a Growth Field: the map plus how to read it on this frame.
struct EvaluatedGrowthParameter final {
  std::shared_ptr<const GrowthSolveInput> input;
  GrowthOutput output{GrowthOutput::age};
  double clock{};  // Distance the front has travelled, in document units.
  double trail_length{1};
  double softness{};
  double push{};
  double direction_smoothing{};
  AffineTransform owner_to_solve;
  AffineTransform solve_to_owner;
  int channel{2};  // 0 or 1: this axis of a Vector2 Value layer. 2: the scalar Output.
  bool invert{}, value{};
  FieldBlendMode blend{FieldBlendMode::replace};
  double strength{1}, low{}, high{1}, base{}, neutral{}, minimum{}, maximum{1};
  // The layer under this one when several Growth layers drive the parameter; bottom first.
  std::shared_ptr<const EvaluatedGrowthParameter> below;
  friend bool operator==(const EvaluatedGrowthParameter& a, const EvaluatedGrowthParameter& b) {
    const auto same_input = a.input == b.input || (a.input && b.input && a.input->key == b.input->key &&
        a.input->image == b.input->image);
    const auto same_below = a.below == b.below || (a.below && b.below && *a.below == *b.below);
    return same_input && same_below && a.output == b.output && a.clock == b.clock && a.trail_length == b.trail_length &&
        a.softness == b.softness && a.push == b.push && a.direction_smoothing == b.direction_smoothing &&
        a.owner_to_solve == b.owner_to_solve && a.channel == b.channel && a.invert == b.invert &&
        a.value == b.value && a.blend == b.blend && a.strength == b.strength && a.low == b.low &&
        a.high == b.high && a.base == b.base && a.neutral == b.neutral && a.minimum == b.minimum &&
        a.maximum == b.maximum;
  }
};
}  // namespace vecto::core
