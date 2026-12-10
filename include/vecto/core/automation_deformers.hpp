#pragma once
// API-009 deformers over explicit targets (docs/slices/API-009-deformers.md): a describe of
// scope/configuration and the desktop's deformer commands that are not property edits.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kDeformerEditTargets = 64, kDeformerKnotEdits = 256, kDeformerRemapPoints = 64,
                             kDeformerInputs = 256, kDeformerStack = 64;

struct DeformerDescription final {
  Uuid id;
  std::optional<BendIntent> intent;  // authored base; empty for a non-deformer
  std::string kind;                  // modifier.deformer.<name>
  bool enabled{};
  // `children` (it deforms its nested inputs), `parent` or `artboard` (a leaf modifier of that scope).
  std::string scope;
  std::optional<Uuid> parent;
  std::vector<Uuid> inputs;  // nested inputs in order (first kDeformerInputs); Fields/Effectors configure
  std::size_t input_count{};
  // The parent's (or artboard root's) leaf deformers in Object Manager order (first kDeformerStack).
  std::vector<Uuid> stack;
  std::size_t stack_count{};
  std::optional<std::size_t> index;  // this deformer's place in `stack`
  std::optional<Uuid> output_owner;  // the branch whose published output it deforms
};
struct DeformerDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<DeformerDescription> targets;
  AutomationState state;
};

enum class DeformerEditKind { reset_targets, grid_warp_knots, noise_remap, envelope_coordinates, envelope_reset_corner };
// Only the given fields change; `reset` restores the knot's identity position and handles.
struct DeformerKnotEdit final {
  std::string id;
  std::optional<Point> position, handle_u, handle_v;
  std::optional<bool> linked;
  bool reset{};
};
// An existing point (by the primary's point ID) keeps unspecified fields; a point without an ID is new.
struct DeformerRemapPoint final {
  std::string id;
  std::optional<double> position, value;
  std::optional<Point> in_handle, out_handle;
  std::optional<bool> linked;
};
struct DeformerEditRequest final {
  DeformerEditKind kind{DeformerEditKind::reset_targets};
  std::vector<std::string> targets;
  std::vector<DeformerKnotEdit> knots;     // grid_warp_knots
  std::vector<DeformerRemapPoint> remap;   // noise_remap
  bool replace_values{};                   // noise_remap: the preset/reset replacement
  EnvelopeCoordinateMode mode{EnvelopeCoordinateMode::normalized};  // envelope_coordinates
  std::size_t component{};                 // envelope_reset_corner: 0..7
};
struct DeformerEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<Uuid> selection;
  std::size_t kept{};  // envelope_coordinates: Envelopes whose keyed/graph-driven corners kept their values
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
