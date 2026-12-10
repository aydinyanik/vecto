#include "node_graph_write_validation.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/node_graph.hpp"

#include <algorithm>
#include <array>

namespace vecto::core::graph_engine {
bool graph_write_cannot_fail(const PropertyBinding& binding) noexcept {
  // VECTO_TRANSFORM_CHANNEL (transform_authored_properties.inc): the write returns false only when
  // mutable_transform(owner) is null, which is exactly when the read (and so the type check) fails.
  static const std::array<const AuthoredProperty*, 7> channels = [] {
    std::array<const AuthoredProperty*, 7> result{};
    constexpr std::array<std::string_view, 7> ids{kTransformPositionX, kTransformPositionY, kTransformRotation,
                                                  kTransformScaleX, kTransformScaleY, kTransformOriginX, kTransformOriginY};
    for (std::size_t i = 0; i < ids.size(); ++i) result[i] = bind_authored_property(ids[i]).property;
    return result;
  }();
  return binding.property && std::ranges::find(channels, binding.property) != channels.end();
}

bool GraphWriteValidation::apply(const Uuid& owner, std::string_view property, const AnimationValue& value,
                                 const PropertyBinding& named) {
  if (!copy_ && graph_write_cannot_fail(named)) {
    const bool valid = bool(graph_property_sample_binding(document_, owner, property, value, named));
    if (valid) accepted_.push_back({owner, property, value});
    return valid;
  }
  if (!copy_) {
    copy_ = document_;
    for (const auto& write : accepted_)
      (void)apply_graph_property_sample(*copy_, {{}, write.owner, std::string(write.property), write.value});
    accepted_.clear();
  }
  return apply_graph_property_sample(*copy_, {{}, owner, std::string(property), value});
}
}  // namespace vecto::core::graph_engine
