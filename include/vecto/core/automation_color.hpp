#pragma once
// API-040 document color management (docs/slices/API-040-color-management.md): a side-effect free describe of the
// document's editing profile, CMYK profile, saved proof setup, Blend Mode Space, Compositing Precision, 3D Rendering
// Space and the General › Precision override of explicit objects; one native ColorCommands command per edit.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/compositing_precision.hpp"
#include "vecto/core/icc_profile_resource.hpp"
#include "vecto/core/proof_setup.hpp"
#include "vecto/core/rendering_space.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kColorTargets = 256, kColorOverrides = 1024;

struct ColorObjectPrecision final {
  std::string id;
  std::optional<CompositingPrecision> precision;  // Empty: Inherit.
  CompositingPrecision effective{};
};
struct ColorDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  ColorProfile profile{};
  DocumentColorIntent intent;
  IccProfileRef cmyk_profile;
  ProofSetup proof;
  BlendModeSpace blend_mode_space{};
  CompositingPrecision compositing_precision{};
  RenderingSpace rendering_space{};
  std::vector<ColorObjectPrecision> objects;  // The named targets.
  std::vector<std::string> overrides;         // Every object with its own Precision, in Object Manager order.
  bool overrides_truncated{};
  // Artboard Settings › Output of every artboard: a built-in profile, a custom ICC resource, or neither (Same as
  // document).
  struct ArtboardOutput final {
    Uuid id;
    std::string name;
    std::optional<ColorProfile> profile;
    IccProfileRef icc;
  };
  std::vector<ArtboardOutput> artboards;
  AutomationState state;
};

enum class ColorEditKind { profile, cmyk_profile, proof_setup, blend_mode_space, compositing_precision,
                           rendering_space, object_precision, artboard_output };
// profile: `editing` is Edit › Document Color Profile (new colors only); Assign keeps every RGB number, Convert keeps
// appearance. cmyk_profile: Assign keeps every ink number, Convert re-derives inks.
enum class ColorChange { editing, assign, convert };
struct ColorEditRequest final {
  ColorEditKind kind{ColorEditKind::profile};
  ColorChange change{ColorChange::editing};
  ColorProfile profile{};
  IccProfileRef cmyk_profile;  // Empty: None (uncalibrated).
  // proof_setup: the members given replace the saved setup's; the rest stay.
  std::optional<IccProfileRef> proof_profile;
  std::optional<ProofIntent> proof_intent;
  std::optional<bool> simulate_paper, simulate_ink;
  BlendModeSpace blend_mode_space{};
  CompositingPrecision compositing_precision{};
  RenderingSpace rendering_space{};
  std::vector<std::string> targets;                     // object_precision
  std::optional<CompositingPrecision> object_precision;  // object_precision; empty: Inherit
  // artboard_output: the artboard and its delivery profile (both empty: Same as document; `output_icc` set: custom).
  std::string artboard;
  std::optional<ColorProfile> output_profile;
  IccProfileRef output_icc;
};
struct ColorEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
