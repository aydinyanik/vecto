#pragma once
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/appearance.hpp"
#include <algorithm>
#include <cmath>
#include <type_traits>

namespace vecto::core {
inline std::string appearance_compositing_property(const Uuid& entry,std::string_view field) {
  return "appearance.entry."+entry.text()+".compositing."+std::string(field);
}
inline bool has_appearance_compositing_patch(const AppearanceProperties& properties) {
  bool present{};
#define APPEARANCE_FIELD(MEMBER,LOW,HIGH) present=present || properties.MEMBER.has_value();
#include "appearance_compositing_animation_fields.inc"
#undef APPEARANCE_FIELD
  return present;
}
template<class Entry,class Visitor>
bool visit_appearance_compositing_field(Entry& entry,std::string_view field,Visitor&& visitor) {
#define APPEARANCE_FIELD(MEMBER,LOW,HIGH) if(field==#MEMBER) return visitor(entry.MEMBER,double(LOW),double(HIGH));
#include "appearance_compositing_animation_fields.inc"
#undef APPEARANCE_FIELD
  return false;
}
template<class T> AnimationValue appearance_compositing_value(T value) {
  if constexpr(std::is_same_v<T,BlendMode>) return std::string(blend_mode_name(value));
  else return value;
}
template <class D> [[nodiscard]] match_const_t<D, AppearanceEntry>* appearance_compositing_target_in(D& doc,const Uuid& owner,std::string_view& property) {
  if(!property.starts_with("appearance.entry.") || property.find(".compositing.",17)==std::string_view::npos) return nullptr;
  const auto tail=property.substr(17);
  auto* entries=appearance_entries_in(doc, appearance_property_target(doc, owner, property));
  if(entries) for (auto& entry:*entries)
    if(tail.starts_with(entry.id.text()) && tail.substr(entry.id.text().size()).starts_with(".compositing.")) {
      property=tail.substr(entry.id.text().size()+13); return &entry;
    }
  return nullptr;
}
[[nodiscard]] inline const AppearanceEntry* appearance_compositing_target(const Document& doc,const Uuid& owner,std::string_view& property) { return appearance_compositing_target_in(doc, owner, property); }
[[nodiscard]] inline AppearanceEntry* mutable_appearance_compositing_target(Document& doc,const Uuid& owner,std::string_view& property) { return appearance_compositing_target_in(doc, owner, property); }
inline bool valid_appearance_compositing_value(const AppearanceEntry& entry,std::string_view field,const AnimationValue& value) {
  return visit_appearance_compositing_field(entry,field,[&](const auto& member,double,double) {
    if constexpr(std::is_same_v<std::remove_cvref_t<decltype(member)>,BlendMode>) {
      const auto* text=std::get_if<std::string>(&value);
      const auto mode=text ? parse_blend_mode(*text) : std::nullopt;
      return mode && is_public_blend_mode(*mode);
    } else if constexpr(std::is_same_v<std::remove_cvref_t<decltype(member)>,bool>) return std::holds_alternative<bool>(value);
    else {const auto* number=std::get_if<double>(&value); return number && std::isfinite(*number);}
  });
}
inline std::optional<AnimationValue> appearance_compositing_base(const Document& doc,const Uuid& owner,std::string_view property) {
  const auto* entry=appearance_compositing_target(doc,owner,property);
  if(!entry) return std::nullopt;
  std::optional<AnimationValue> result;
  visit_appearance_compositing_field(*entry,property,[&](const auto& value,double,double) {result=appearance_compositing_value(value); return true;});
  return result;
}
inline bool apply_appearance_compositing_animation(Document& doc,const AnimationSample& sample) {
  auto field=std::string_view(sample.property);
  auto* entry=mutable_appearance_compositing_target(doc,sample.owner,field);
  if(!entry || !valid_appearance_compositing_value(*entry,field,sample.value)) return false;
  return visit_appearance_compositing_field(*entry,field,[&](auto& member,double low,double high) {
    if constexpr(std::is_same_v<std::remove_cvref_t<decltype(member)>,BlendMode>) member=*parse_blend_mode(std::get<std::string>(sample.value));
    else if constexpr(std::is_same_v<std::remove_cvref_t<decltype(member)>,bool>) member=std::get<bool>(sample.value);
    else member=std::clamp(std::get<double>(sample.value),low,high);
    return true;
  });
}
} // namespace vecto::core
