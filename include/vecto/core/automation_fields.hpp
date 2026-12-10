#pragma once
// API-010 Fields and Effectors over explicit IDs (docs/slices/API-010-fields.md): creation through
// the desktop's Field/Effector menus, a describe of their wiring and the Fields tab, Effector list
// and remap-curve commands.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kFieldTargets = 16, kFieldLayers = 256, kFieldEffectors = 64, kFieldProfilePoints = 64,
                             kFieldUsedBy = 64, kFieldAttributes = 64;

struct FieldProfileDescription final {
  std::string name;
  std::vector<SplineProfilePoint> points;
};
struct FieldDescription final {
  Uuid id;
  std::string role;  // "field", "effector" or empty
  std::string kind;  // field.<name> / effector.<name>
  bool enabled{};
  std::vector<FieldProfileDescription> profiles;
  std::vector<Uuid> used_by;  // owners whose Field layers or Effector lists reference this object
  std::size_t used_by_count{};
  std::optional<std::vector<FieldAssignment>> layers;        // when the target owns a Field layer list
  std::size_t layer_count{};                                 // before the per-call description bound
  std::optional<std::vector<EffectorAssignment>> effectors;  // when the target is an Effector generator
};
struct FieldDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<FieldDescription> targets;
  AutomationState state;
};

// A layer of a replacement list: `id` names one of the owner's current layers (only the given
// settings change); without it the layer is new, and its optional `key` lets later layers of the
// same list name it as their `parent`.
struct FieldLayerSpec final {
  std::string id, key;
  std::optional<FieldLayerKind> kind;
  std::string field;          // a new source layer's Field
  bool parent_set{};          // false: keep (existing) / root (new)
  std::string parent;         // empty: the root
  std::optional<bool> enabled;
  std::optional<std::string> name;
  std::optional<FieldLayerMode> mode;
  std::optional<FieldBlendMode> blend;
  std::optional<double> strength, low, high, input_low, input_high;
  std::optional<FieldValueType> value_type;
  std::optional<Point> vector_low, vector_high;
  std::optional<std::vector<std::string>> attributes;
  std::optional<FieldCloneSpace> clone_space;
  std::optional<FieldPointSampling> point_sampling;
  std::optional<FieldPointDetail> point_detail;
  std::optional<FieldGrowthOutput> growth_output;
  std::optional<FieldEchoResponse> echo_response;
  std::optional<double> echo_frames, echo_fade, echo_spring, echo_damping;
  std::optional<std::vector<DeformerRemapPoint>> remap;  // F-Curve Remap layers
};
struct FieldLayerList final {
  std::string owner;
  std::vector<FieldLayerSpec> layers;
};
struct FieldAssignDestination final {
  std::string owner;
  std::string parent;  // a group layer; empty: the root
  std::optional<std::size_t> index;  // sibling gap; empty: the end
};
// An Effector already in the list keeps unspecified fields; a new one takes the desktop defaults.
struct FieldEffectorSpec final {
  std::string effector;
  std::optional<double> strength;
  std::optional<GeneratedMemberAnchor> member_anchor;
  std::optional<TextEffectorGrouping> text_grouping;
};

enum class FieldEditKind { layers, assign, effectors, profile, objects };
struct FieldEditRequest final {
  FieldEditKind kind{FieldEditKind::layers};
  std::vector<FieldLayerList> lists;                      // layers
  std::string source;                                     // assign
  std::vector<FieldAssignDestination> destinations;       // assign
  std::vector<std::string> attributes{"*"};               // assign
  std::string owner;                                      // effectors
  std::vector<FieldEffectorSpec> effectors;               // effectors
  std::vector<std::string> targets;                       // profile
  std::string profile;                                    // profile
  std::vector<DeformerRemapPoint> points;                 // profile
  bool replace_values{};                                  // profile
  std::string list;                                       // objects: owner is the Field
  std::vector<std::string> objects;                       // objects: replaces the list
};
struct FieldEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<std::pair<Uuid, Uuid>> added;  // (owner, layer) of each new layer
  std::vector<Uuid> created, selection;      // assign: Path/Image Fields it created; the selection after
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};

// Profiles a Field or Effector exposes through this API (Sound curves are the audio family's).
[[nodiscard]] std::vector<std::string_view> automation_field_profiles(const Document&, const Uuid&);
// The generators whose Effector list set_effector_assignments edits (the Effectors tab's owners).
[[nodiscard]] bool automation_effector_owner(const Document&, const Uuid&);
// The IDs describe/assign/set_layers resolve (existing nodes only, so untrusted text is never interned):
// hierarchy nodes, material tags and every FX and audio effect, whose Fields tabs are Field layer lists.
[[nodiscard]] std::unordered_map<std::string_view, Uuid> automation_field_nodes(const Document&);
}  // namespace vecto::core
