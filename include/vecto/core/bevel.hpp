#pragma once
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/noise.hpp"
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>

namespace vecto::core {
enum class BevelMode { inner, outer, emboss, pillow, stroke };
enum class BevelTechnique { smooth, chisel_hard, chisel_soft };
enum class BevelProfile { round, chamfer, concave, knife, stepped, double_ridge, groove, custom };
enum class BevelCorner { miter, bevel, round };
inline constexpr Color kBevelWhite{255,255,255,255}, kBevelBlack{0,0,0,255};
template<class T> inline constexpr auto bevel_enum_names = std::array<std::string_view,0>{};
template<> inline constexpr auto bevel_enum_names<BevelMode> =
    std::array<std::string_view,5>{"inner", "outer", "emboss", "pillow", "stroke"};
template<> inline constexpr auto bevel_enum_names<BevelTechnique> =
    std::array<std::string_view,3>{"smooth", "chisel_hard", "chisel_soft"};
template<> inline constexpr auto bevel_enum_names<BevelProfile> =
    std::array<std::string_view,8>{"round", "chamfer", "concave", "knife", "stepped", "double_ridge", "groove", "custom"};
template<> inline constexpr auto bevel_enum_names<BevelCorner> =
    std::array<std::string_view,3>{"miter", "bevel", "round"};
template<class T> constexpr std::string_view bevel_enum_name(T value) {
  if constexpr (std::is_same_v<T,BlendMode>) return blend_mode_name(value);
  else {
    const auto index=static_cast<std::size_t>(value);
    return index<bevel_enum_names<T>.size()?bevel_enum_names<T>[index]:"";
  }
}
template<class T> constexpr std::optional<T> parse_bevel_enum(std::string_view text) {
  if constexpr (std::is_same_v<T,BlendMode>) {
    const auto mode=parse_blend_mode(text);
    return mode && is_public_blend_mode(*mode)?mode:std::nullopt;
  } else {
    for (std::size_t i=0;i<bevel_enum_names<T>.size();++i)
      if (bevel_enum_names<T>[i]==text) return static_cast<T>(i);
    return std::nullopt;
  }
}
constexpr bool bevel_spans_outline(BevelMode mode) {return mode==BevelMode::emboss || mode==BevelMode::pillow;}
constexpr bool bevel_has_outer(BevelMode mode) {return mode==BevelMode::outer || bevel_spans_outline(mode);}
inline constexpr std::array<std::string_view,3> kBevelProfileNames{"inner", "outer", "gloss"};
inline std::string effect_bevel_point_field(std::size_t channel,const Uuid& point,std::string_view field) {
  return "bevel.profile." + std::string(kBevelProfileNames[channel]) + ".point." + point.text() + "." + std::string(field);
}
struct BevelSettings final {
#define BEVEL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) TYPE MEMBER{DEFAULT};
#include "bevel_fields.inc"
#undef BEVEL_FIELD
  friend bool operator==(const BevelSettings&,const BevelSettings&)=default;
};
struct BevelPatch final {
#define BEVEL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) std::optional<TYPE> MEMBER;
#include "bevel_fields.inc"
#undef BEVEL_FIELD
  friend bool operator==(const BevelPatch&,const BevelPatch&)=default;
};
inline void apply_bevel_patch(BevelSettings& value,const BevelPatch& patch) {
#define BEVEL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(patch.MEMBER) value.MEMBER=*patch.MEMBER;
#include "bevel_fields.inc"
#undef BEVEL_FIELD
}
template<class T> bool valid_bevel_field(T value,double low,double high) {
  if constexpr(std::is_same_v<T,Color>) return valid_color(value);
  else if constexpr(std::is_same_v<T,BlendMode>) return is_public_blend_mode(value);
  else if constexpr(std::is_enum_v<T>) return !bevel_enum_name(value).empty();
  else return std::isfinite(double(value)) && double(value) >= low && double(value) <= high;
}
inline bool valid_bevel(const BevelSettings& value) {
#define BEVEL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) if(!valid_bevel_field(value.MEMBER,LOW,HIGH)) return false;
#include "bevel_fields.inc"
#undef BEVEL_FIELD
  return true;
}
// Profile topology is edited transactionally; only stable point coordinates key.
struct BevelProfileProperties final {
  std::size_t channel{}; // inner/main, outer, gloss
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const BevelProfileProperties&,const BevelProfileProperties&)=default;
};
} // namespace vecto::core
