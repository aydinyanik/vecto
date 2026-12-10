#pragma once
// Retarget Maps over the automation bridge (retargeting R2; plan section 10.2): side-effect free
// describes of the document's maps with their reports and suggested pairs, and one
// TimelineCommands Create, Set, Remove, Make Reverse or Mirror command per edit. Rig setup,
// never animated.
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/retarget_map.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
// Maps one describe returns; filter by `maps`, `source` or `target` for more.
inline constexpr std::size_t kRetargetMapsDescribed = 64;

struct RetargetMapView final {
  RetargetMap map;
  RetargetMapReport report;
  // Suggest Pairs (only when asked): pairs for chains the map leaves unpaired, nothing stored.
  std::optional<std::vector<RetargetChainPair>> suggestions;
};

struct RetargetMapDescribeRequest final {
  std::vector<std::string> maps;  // map IDs; empty: every map matching source and target
  std::string source;             // character root; empty: any
  std::string target;             // character root; empty: any
  std::string clip_source;        // an animation source whose own unpaired items the reports add
  const RigSynonyms* synonyms{};  // Suggest Pairs with these synonyms; no suggestions without
};

struct RetargetMapDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<RetargetMapView> maps;
  AutomationState state;
};

// create starts a map without pairs; set replaces the whole map; reverse is Make Reverse Map;
// mirror adds the mirrored partner of every pair (mirror_retarget_pairs).
enum class RetargetMapEditKind : std::uint8_t { create, set, remove, reverse, mirror };

struct RetargetMapEditRequest final {
  RetargetMapEditKind kind{RetargetMapEditKind::create};
  std::string map;     // set, remove, reverse, mirror
  std::string source;  // create
  std::string target;  // create
  // set: the whole map; an empty source or target keeps the stored one.
  std::optional<RetargetMap> value;
  const RigSynonyms* synonyms{};  // mirror's side words; the starter list without one
};

struct RetargetMapEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  bool committed{}, history_recorded{};
  std::string label;
  std::string map;  // the created (create, reverse) or edited map's ID
  AutomationState state;
};

}  // namespace vecto::core
