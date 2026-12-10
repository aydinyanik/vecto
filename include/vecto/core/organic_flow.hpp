#pragma once
#include "vecto/core/image_channel.hpp"
#include "vecto/core/noise.hpp"
#include <cmath>
#include <type_traits>

namespace vecto::core {
// Flow is the maximum displacement in owner-local document units. Speed advances
// the reaction/advection state; Restore relaxes that state, never image opacity.
struct OrganicFlowSettings final {
#define ORGANIC_FLOW_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "organic_flow_fields.inc"
#undef ORGANIC_FLOW_FIELD
  ScalarNoiseSettings noise{};
  std::vector<SplineProfilePoint> source_remap{};
  friend bool operator==(const OrganicFlowSettings&, const OrganicFlowSettings&) = default;
};
struct OrganicFlowPatch final {
#define ORGANIC_FLOW_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER{};
#include "organic_flow_fields.inc"
#undef ORGANIC_FLOW_FIELD
  friend bool operator==(const OrganicFlowPatch&, const OrganicFlowPatch&) = default;
};
inline void apply_organic_flow_patch(OrganicFlowSettings& value, const OrganicFlowPatch& patch) {
#define ORGANIC_FLOW_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "organic_flow_fields.inc"
#undef ORGANIC_FLOW_FIELD
}
inline bool valid_organic_flow(const OrganicFlowSettings& settings) {
  const auto valid=[](auto value,double low,double high) {
    if constexpr (std::is_same_v<decltype(value),ImageFieldChannel>) return !image_field_channel_name(value).empty();
    else return std::isfinite(double(value)) && double(value)>=low && double(value)<=high;
  };
#define ORGANIC_FLOW_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) if (!valid(settings.MEMBER, LOW, HIGH)) return false;
#include "organic_flow_fields.inc"
#undef ORGANIC_FLOW_FIELD
  return valid_scalar_noise_settings(settings.noise);
}
inline std::string organic_source_remap_field(const Uuid& point,std::string_view field) {
  return "organic_flow.source_remap.point."+point.text()+"."+std::string(field);
}
struct OrganicSourceRemapProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const OrganicSourceRemapProperties&,const OrganicSourceRemapProperties&)=default;
};
} // namespace vecto::core
