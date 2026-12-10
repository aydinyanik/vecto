#pragma once
namespace vecto::core {
struct DrawItem;
struct EvaluatedScene;
// Conservative semantic comparison of immutable evaluated inputs.
[[nodiscard]] bool same_evaluated_input(const DrawItem&, const DrawItem&);
[[nodiscard]] bool same_reference_scene(const EvaluatedScene&, const EvaluatedScene&);
}
