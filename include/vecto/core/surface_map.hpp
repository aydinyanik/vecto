#pragma once
#include "vecto/core/normal_map.hpp"
#include "vecto/core/raster_transform.hpp"
#include "vecto/core/noise.hpp"

namespace vecto::core {
enum class SurfaceMapMode { refraction, reflection };
enum class SurfaceMapSource { artwork_behind, object };
template<class T> inline constexpr auto surface_map_enum_names = std::array<std::string_view,0>{};
template<> inline constexpr auto surface_map_enum_names<SurfaceMapMode> =
    std::array<std::string_view,2>{"refraction","reflection"};
template<> inline constexpr auto surface_map_enum_names<SurfaceMapSource> =
    std::array<std::string_view,2>{"artwork_behind","object"};
template<> inline constexpr auto surface_map_enum_names<NormalMapConvention> = normal_map_enum_names<NormalMapConvention>;
template<> inline constexpr auto surface_map_enum_names<RasterTransformEdge> = raster_transform_edge_names;
template<class T> constexpr std::string_view surface_map_enum_name(T value) {
  const auto index=static_cast<std::size_t>(value);
  return index<surface_map_enum_names<T>.size()?surface_map_enum_names<T>[index]:"";
}
template<class T> constexpr std::optional<T> parse_surface_map_enum(std::string_view value) {
  for(std::size_t i=0;i<surface_map_enum_names<T>.size();++i)
    if(value==surface_map_enum_names<T>[i]) return static_cast<T>(i);
  return {};
}
struct SurfaceMapSettings final {
#define SURFACE_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) TYPE MEMBER{DEFAULT};
#include "surface_map_fields.inc"
#undef SURFACE_FIELD
  std::vector<SplineProfilePoint> response;
  friend bool operator==(const SurfaceMapSettings&,const SurfaceMapSettings&)=default;
};
struct SurfaceMapPatch final {
#define SURFACE_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) std::optional<TYPE> MEMBER;
#include "surface_map_fields.inc"
#undef SURFACE_FIELD
  friend bool operator==(const SurfaceMapPatch&,const SurfaceMapPatch&)=default;
};
inline void apply_surface_map_patch(SurfaceMapSettings& settings,const SurfaceMapPatch& patch) {
#define SURFACE_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(patch.MEMBER) settings.MEMBER=*patch.MEMBER;
#include "surface_map_fields.inc"
#undef SURFACE_FIELD
}
inline bool valid_surface_map(const SurfaceMapSettings& settings) {
  const auto valid=[](auto value,double low,double high) {
    if constexpr(std::is_enum_v<decltype(value)>) return !surface_map_enum_name(value).empty();
    else return std::isfinite(double(value)) && double(value)>=low && double(value)<=high;
  };
#define SURFACE_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(!valid(settings.MEMBER,LOW,HIGH)) return false;
#include "surface_map_fields.inc"
#undef SURFACE_FIELD
  return true;
}
inline std::string surface_response_field(const Uuid& point,std::string_view field) {
  return "surface_map.response.point."+point.text()+"."+std::string(field);
}
struct SurfaceResponseProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const SurfaceResponseProperties&,const SurfaceResponseProperties&)=default;
};
// Face-on to grazing. Editable glass-like reflectance for a typical IOR of 1.5;
// curve Y is the actual reflection fraction, including an artistic zero.
inline std::vector<SplineProfilePoint> default_surface_response() {
  return {{make_uuid_v7(),0,.04,{}, {.7,0}}, {make_uuid_v7(),1,1,{-.1,-.5},{}}};
}
} // namespace vecto::core
