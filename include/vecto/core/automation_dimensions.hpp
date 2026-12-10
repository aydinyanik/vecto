#pragma once
// API-043 (docs/slices/API-043-remaining-creation.md): Live Dimensions over explicit attachment points — the attachment
// points the Dimension tool snaps to, Dimension creation (the tool's two clicks and placement click) through API-006's
// creation flow, re-attaching an endpoint (the inspector's Pick Start/End) — and Create Selection Object from explicit
// members (the Object Manager command).
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/dimension.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kDimensionTargets = 64, kDimensionPoints = 256;

// One attachment point of an object, exactly one of: the curve anchor ID, the parametric shape's semantic control ID
// (both as listed by describe_dimensions) or the point's 1-based ordinal in that list (the label's "Point N").
struct DimensionEndpointRequest final {
  std::string object;
  std::optional<std::string> anchor;
  std::optional<std::uint32_t> semantic;
  std::optional<std::size_t> ordinal;
};
struct DimensionCreateRequest final {
  CreateRequest context;  // insertion mode, references, primary (kind unused); selection-aware creates normally
  DimensionEndpointRequest start, end;
  std::optional<double> offset;  // the placement click's distance from the measured line (default 32)
};
struct DimensionAttachRequest final {
  std::vector<std::string> targets;  // Live Dimensions
  bool start{true};
  DimensionEndpointRequest point;
};
struct DimensionObjectState final {
  Uuid id;
  std::optional<DimensionIntent> dimension;  // a Live Dimension: its endpoints and settings
  std::string start_label, end_label;
  std::optional<DimensionMeasurement> measurement;
  std::string problem;  // why the measurement is unavailable (an endpoint deleted or unresolved)
  std::vector<AttachmentPoint> points;  // the object's attachment points, world space, first kDimensionPoints
  std::size_t point_count{};
};
struct DimensionDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<DimensionObjectState> objects;
  AutomationState state;
};
}  // namespace vecto::core
