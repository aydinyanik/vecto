#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/document_primitives.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
class HierarchyCommands;
struct EvaluatedScene;
// Creation joins a sole artboard layer or shares a new wrapper; lifecycle moves
// retain the explicitly requested destination slots.
enum class Layer3DNormalizationPolicy { target_layer, preserve_destination_slots };
struct ActionResult;

struct Layer3DWrapperPlan final {
  Uuid artboard;
  std::optional<Uuid> parent;
  std::size_t index{};
  std::vector<Uuid> roots;
  std::optional<Uuid> existing_layer;
  std::optional<Uuid> settings_source;
  TransformIntent transform;
};

// Transient command data. The COW snapshot retains authored settings and disabled
// tracks when the operation has already removed their previous layer owner.
struct Layer3DNormalizationPlan final {
  std::shared_ptr<const Document> before;
  std::vector<Layer3DWrapperPlan> wrappers;
  std::string diagnostic;
};

// The artboard's 3D Layer that creation joins: its only one (none with zero or several).
[[nodiscard]] std::optional<Uuid> sole_artboard_layer(const Document&, const Uuid& artboard);
// A new, empty 3D Layer (default settings, unplaced) on top of `artboard`; an empty id when it cannot be made.
[[nodiscard]] Uuid create_artboard_layer_3d(Document& candidate, const Uuid& artboard);

[[nodiscard]] Layer3DNormalizationPlan plan_layer_3d_normalization(
    const Document& before, const Document& candidate,
    std::span<const Uuid> affected_roots,
    Layer3DNormalizationPolicy policy = Layer3DNormalizationPolicy::preserve_destination_slots,
    std::span<const Uuid> source_roots = {}, const EvaluatedScene* scene = nullptr);

class Layer3DAuthoring final {
 public:
  // Borrows the command component for the duration of one synchronous operation.
  explicit Layer3DAuthoring(HierarchyCommands& hierarchy) noexcept;
  [[nodiscard]] ActionResult apply(Document&, const Layer3DNormalizationPlan&);
  [[nodiscard]] static ActionResult preflight(const Document& before, const Document& candidate);
 private:
  HierarchyCommands& hierarchy_;
};
}  // namespace vecto::core
