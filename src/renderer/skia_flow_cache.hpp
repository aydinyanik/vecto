#pragma once
#include "skia_optical_flow.hpp"
#include <string>
#include <memory>
namespace vecto::core { struct DrawItem; }
namespace vecto::renderer::detail {
// Shares the existing byte-bounded retime flow ledger across both consumers.
[[nodiscard]] std::optional<FlowField> cached_flow(SkCanvas&, const core::DrawItem&,
    const sk_sp<SkImage>&, const sk_sp<SkImage>&, const FlowSettings&, SceneDrawMetrics&);
[[nodiscard]] std::optional<FlowField> cached_evaluated_flow(SkCanvas&, const std::string& input_identity,
    const std::shared_ptr<const core::DrawItem>&, const std::shared_ptr<const core::DrawItem>&,
    const sk_sp<SkImage>&, const sk_sp<SkImage>&, const FlowSettings&, SceneDrawMetrics&);
// The retained estimate of an evaluated-input pair, without estimating one.
[[nodiscard]] std::optional<FlowField> find_evaluated_flow(SkCanvas&, const std::string& input_identity,
    const std::shared_ptr<const core::DrawItem>&, const std::shared_ptr<const core::DrawItem>&,
    const FlowSettings&, SceneDrawMetrics&);
// Retain a completed pair, including a consumer-specific residual, under its
// own identity. Uses the same bounded CPU/GPU ledger as estimated pairs.
void store_evaluated_flow(SkCanvas&, const std::string& input_identity,
    const std::shared_ptr<const core::DrawItem>&, const std::shared_ptr<const core::DrawItem>&,
    const FlowSettings&, const FlowField&);
void clear_flow_cache() noexcept;
}
