#pragma once
#include "vecto/core/noise_texture.hpp"
#include <array>
#include <type_traits>

namespace vecto::core {
enum class ContourSource { luminosity, hue, saturation, red, green, blue, alpha };
enum class ContourStart { center, max, min };
enum class ContourDistribution { divide, spacing };
inline constexpr Color kContourWhite{255,255,255,255};
template<class T> inline constexpr auto contour_enum_names = std::array<std::string_view,0>{};
template<> inline constexpr auto contour_enum_names<ContourSource> =
    std::array<std::string_view,7>{"luminosity","hue","saturation","red","green","blue","alpha"};
template<> inline constexpr auto contour_enum_names<ContourStart> =
    std::array<std::string_view,3>{"center","max","min"};
template<> inline constexpr auto contour_enum_names<ContourDistribution> =
    std::array<std::string_view,2>{"divide","spacing"};
template<class T> constexpr std::string_view contour_enum_name(T value) {
  const auto index=static_cast<std::size_t>(value);
  return index<contour_enum_names<T>.size()?contour_enum_names<T>[index]:"";
}
template<class T> constexpr std::optional<T> parse_contour_enum(std::string_view text) {
  for(std::size_t i=0;i<contour_enum_names<T>.size();++i)
    if(contour_enum_names<T>[i]==text) return static_cast<T>(i);
  return {};
}
struct ContourSettings final {
#define CONTOUR_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) TYPE MEMBER{DEFAULT};
#include "contour_lines_fields.inc"
#undef CONTOUR_FIELD
  std::vector<GradientStop> stops;
  std::vector<SplineProfilePoint> remap;
  friend bool operator==(const ContourSettings&,const ContourSettings&)=default;
};
struct ContourPatch final {
#define CONTOUR_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) std::optional<TYPE> MEMBER;
#include "contour_lines_fields.inc"
#undef CONTOUR_FIELD
  friend bool operator==(const ContourPatch&,const ContourPatch&)=default;
};
inline void apply_contour_patch(ContourSettings& value,const ContourPatch& patch) {
#define CONTOUR_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(patch.MEMBER) value.MEMBER=*patch.MEMBER;
#include "contour_lines_fields.inc"
#undef CONTOUR_FIELD
}
inline bool valid_contour(const ContourSettings& value) {
  const auto valid=[](const auto& field,double low,double high) {
    using T=std::remove_cvref_t<decltype(field)>;
    if constexpr(std::is_same_v<T,Color>) return valid_color(field);
    else if constexpr(std::is_enum_v<T>) return !contour_enum_name(field).empty();
    else return std::isfinite(double(field)) && double(field)>=low && double(field)<=high;
  };
#define CONTOUR_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(!valid(value.MEMBER,LOW,HIGH)) return false;
#include "contour_lines_fields.inc"
#undef CONTOUR_FIELD
  return true;
}
inline std::string contour_remap_field(const Uuid& point,std::string_view field) {
  return "contour.remap.point."+point.text()+"."+std::string(field);
}
struct ContourRemapProperties final {
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const ContourRemapProperties&,const ContourRemapProperties&)=default;
};
} // namespace vecto::core
