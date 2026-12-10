#pragma once
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/brush_behavior.hpp"
#include "vecto/core/appearance.hpp"
#include <limits>
#include <array>
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
inline std::string stroke_animation_property(const Uuid& entry,std::string_view field) {
  return "appearance.entry."+entry.text()+".stroke."+std::string(field);
}
inline bool has_stroke_animation_patch(const AppearanceProperties& properties) {
  bool present = properties.brush_behavior.has_value() || properties.brush_secondary_color.has_value() || !properties.brush_edits.empty() || !properties.brush_structure.empty();
#define STROKE_FIELD(MEMBER,LOW,HIGH) present=present || properties.MEMBER.has_value();
#include "stroke_animation_fields.inc"
#undef STROKE_FIELD
  return present;
}
template<class Entry,class Visitor>
bool visit_stroke_animation_field(Entry& entry,std::string_view field,Visitor&& visitor) {
  if(entry.kind!=AppearanceEntryKind::stroke) return false;
  constexpr auto largest=std::numeric_limits<double>::max();
#define STROKE_FIELD(MEMBER,LOW,HIGH) if(field==#MEMBER) return visitor(entry.MEMBER,double(LOW),double(HIGH));
#include "stroke_animation_fields.inc"
#undef STROKE_FIELD
  if(!brush_component_animatable(field)) return false;
  return visit_brush_component(brush_behavior_of(entry), field, std::forward<Visitor>(visitor));
}
template<class T> constexpr auto stroke_animation_modes() {
  if constexpr(is_brush_mode<T>) return brush_modes<T>();
  else if constexpr(std::is_same_v<T,StrokeAlignment>) return std::array{
      std::pair{StrokeAlignment::inside,"inside"},std::pair{StrokeAlignment::center,"center"},std::pair{StrokeAlignment::outside,"outside"}};
  else if constexpr(std::is_same_v<T,StrokeCap>) return std::array{
      std::pair{StrokeCap::butt,"butt"},std::pair{StrokeCap::round,"round"},std::pair{StrokeCap::square,"square"}};
  else return std::array{
      std::pair{StrokeJoin::miter,"miter"},std::pair{StrokeJoin::round,"round"},std::pair{StrokeJoin::bevel,"bevel"}};
}
template<class T> std::string_view stroke_animation_mode_name(T value) {
  for(const auto& [mode,name]:stroke_animation_modes<T>()) if(mode==value) return name;
  return {};
}
template<class T> std::optional<T> stroke_animation_mode(std::string_view value) {
  for(const auto& [mode,name]:stroke_animation_modes<T>()) if(value==name) return mode;
  return std::nullopt;
}
template<class T> AnimationValue stroke_animation_value(T value) {
  if constexpr(std::is_enum_v<T>) return std::string(stroke_animation_mode_name(value));
  else if constexpr(std::is_same_v<T,bool>) return value;
  else if constexpr(std::is_integral_v<T>) return std::int64_t(value);
  else return double(value);
}
template <class D> [[nodiscard]] match_const_t<D, AppearanceEntry>* stroke_animation_target_in(D& doc,const Uuid& owner,std::string_view& property) {
  if(!property.starts_with("appearance.entry.")) return nullptr;
  const auto tail=property.substr(17);
  auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, property));
  if(entries) for (auto& entry:*entries)
    if(entry.kind==AppearanceEntryKind::stroke && tail.starts_with(entry.id.text()) &&
        tail.substr(entry.id.text().size()).starts_with(".stroke.")) {
      property=tail.substr(entry.id.text().size()+8); return &entry;
    }
  return nullptr;
}
[[nodiscard]] inline const AppearanceEntry* stroke_animation_target(const Document& doc,const Uuid& owner,std::string_view& property) { return stroke_animation_target_in(doc, owner, property); }
[[nodiscard]] inline AppearanceEntry* mutable_stroke_animation_target(Document& doc,const Uuid& owner,std::string_view& property) { return stroke_animation_target_in(doc, owner, property); }
inline bool valid_stroke_animation_value(const AppearanceEntry& entry,std::string_view field,const AnimationValue& value) {
  return visit_stroke_animation_field(entry,field,[&](const auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<T>) {
      const auto* text=std::get_if<std::string>(&value);
      return text && stroke_animation_mode<T>(*text).has_value();
    } else if constexpr(std::is_same_v<T,bool>) return std::holds_alternative<bool>(value);
    else if constexpr(std::is_integral_v<T>) {const auto* number=std::get_if<std::int64_t>(&value);
      return number && double(*number)>=low && double(*number)<=high;}
    else {const auto* number=std::get_if<double>(&value); return number && std::isfinite(*number) &&
        (!field.starts_with("brush.") || (*number >= low && *number <= high));}
  });
}
inline std::optional<AnimationValue> stroke_animation_base(const Document& doc,const Uuid& owner,std::string_view property) {
  const auto* entry=stroke_animation_target(doc,owner,property);
  if(!entry) return std::nullopt;
  std::optional<AnimationValue> result;
  visit_stroke_animation_field(*entry,property,[&](const auto& value,double,double) {result=stroke_animation_value(value); return true;});
  return result;
}
inline bool apply_stroke_animation(Document& doc,const AnimationSample& sample) {
  auto field=std::string_view(sample.property);
  auto* entry=mutable_stroke_animation_target(doc,sample.owner,field);
  if(!entry || !valid_stroke_animation_value(*entry,field,sample.value)) return false;
  return visit_stroke_animation_field(*entry,field,[&](auto& member,double low,double high) {
    using T=std::remove_cvref_t<decltype(member)>;
    if constexpr(std::is_enum_v<T>) member=*stroke_animation_mode<T>(std::get<std::string>(sample.value));
    else if constexpr(std::is_same_v<T,bool>) member=std::get<bool>(sample.value);
    else if constexpr(std::is_integral_v<T>) member=static_cast<T>(std::get<std::int64_t>(sample.value));
    else member=std::clamp(std::get<double>(sample.value),low,high);
    return true;
  });
}
} // namespace vecto::core
