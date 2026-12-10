#pragma once
#include "vecto/core/document_value_types.hpp"
#include <array>
#include <algorithm>
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto::core {
// The tag's identity, fixed at creation: Physics > Add FLIP Fluid or Add Granular.
enum class FluidMaterial : std::uint8_t { liquid, granular };
inline constexpr std::array<std::string_view,2> kFluidMaterials{"liquid","granular"};
inline std::string_view fluid_material_name(FluidMaterial value) { return kFluidMaterials.at(static_cast<std::size_t>(value)); }
inline std::optional<FluidMaterial> parse_fluid_material(std::string_view value) {
  const auto i=std::ranges::find(kFluidMaterials,value);
  return i==kFluidMaterials.end()?std::nullopt:std::optional{static_cast<FluidMaterial>(i-kFluidMaterials.begin())};
}
inline std::string_view fluid_material_label(FluidMaterial value) { return value==FluidMaterial::granular?"Granular":"FLIP Fluid"; }
enum class FluidDisplay : std::uint8_t { surface, particles, both };
inline constexpr std::array<std::string_view,3> kFluidDisplays{"surface","particles","both"};
inline std::string_view fluid_display_name(FluidDisplay value) { return kFluidDisplays.at(static_cast<std::size_t>(value)); }
inline std::optional<FluidDisplay> parse_fluid_display(std::string_view value) {
  const auto i=std::ranges::find(kFluidDisplays,value);
  return i==kFluidDisplays.end()?std::nullopt:std::optional{static_cast<FluidDisplay>(i-kFluidDisplays.begin())};
}
struct FluidIntent final {
  Uuid id, owner;
  FluidMaterial material{FluidMaterial::liquid};
  bool enabled{true};
  std::optional<Uuid> source;
  FluidDisplay display{FluidDisplay::surface};
  // Data Gradient Data: per-particle age, foam and smoothed velocity, recorded
  // with the simulation and turned into fill channels. Off saves cache memory.
  bool record_data{false};
#define VECTO_FLUID_NUMBER(M,L,LOW,HIGH,D) double M{D};
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
  bool operator==(const FluidIntent&) const = default;
};
// Numbers that only the granular material reads; the inspector hides them for liquids.
inline bool granular_fluid_property(std::string_view property) {
  return property=="fluid.friction_angle"||property=="fluid.cohesion"||property=="fluid.grain_scale";
}
// Numbers that only the liquid material reads (sand forms no foam).
inline bool liquid_fluid_property(std::string_view property) {
  return property=="fluid.foam_speed"||property=="fluid.foam_lifetime";
}
// Material defaults for new tags and Reset. Sand dissipates energy, so it uses
// almost pure PIC transfer (FLIP noise makes flowing grains and their surface
// jitter), and its primary display is the individual grains.
inline FluidIntent default_fluid_intent(FluidMaterial material) {
  FluidIntent value;value.material=material;
  if(material==FluidMaterial::granular) {
    value.display=FluidDisplay::particles;value.flip_ratio=.1;
  }
  return value;
}
inline bool valid_fluid_intent(const FluidIntent& value) {
  if(static_cast<std::size_t>(value.material)>=kFluidMaterials.size())return false;
  if(static_cast<std::size_t>(value.display)>=kFluidDisplays.size())return false;
  if(value.source&&!is_uuid_v7(value.source->text()))return false;
#define VECTO_FLUID_NUMBER(M,L,LOW,HIGH,D) if(!std::isfinite(value.M)||value.M<LOW||value.M>HIGH)return false;
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
  return true;
}
} // namespace vecto::core
