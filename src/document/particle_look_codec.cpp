#include "particle_look_codec.hpp"
#include "document_color_decode.hpp"
#include "serialization_json_value.hpp"
#include "particles_3d_authored_properties.hpp"
#include "vecto/core/particles_3d.hpp"
#include <iomanip>
#include <ostream>
namespace vecto::core {
namespace {
const Json* typed(const Json& value,std::string_view key,Json::Kind kind) {
  const auto* member=value.member(key);return member && member->kind==kind ? member : nullptr;
}
bool profile(const Json* json,std::vector<SplineProfilePoint>& points) {
  if(!json || json->kind!=Json::Kind::array || json->array.size()<2 || json->array.size()>64)return false;
  points.clear();
  for(const auto& item:json->array) {
    const auto* id=typed(item,"id",Json::Kind::string);
    const auto* linked=typed(item,"tangents_linked",Json::Kind::boolean);
    if(!id || !is_uuid_v7(id->string) || !linked)return false;
    SplineProfilePoint point;point.id=Uuid{id->string};point.tangents_linked=linked->boolean;
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) {const auto* v=typed(item,ID,Json::Kind::number);if(!v)return false;point.MEMBER=v->number;}
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    points.push_back(std::move(point));
  }
  return valid_trim_profile(points,1);
}
void profile(std::ostream& out,const std::vector<SplineProfilePoint>& points) {
  out << '[';
  for(std::size_t i=0;i<points.size();++i) {
    if(i)out << ',';
    const auto& p=points[i];out << "{\"id\":\"" << p.id.text() << '\"';
#define PROFILE_FIELD(ID,MEMBER,LOW,HIGH) out << ",\"" ID "\":" << p.MEMBER;
#include "vecto/core/profile_animation_fields.inc"
#undef PROFILE_FIELD
    out << ",\"tangents_linked\":" << (p.tangents_linked?"true":"false") << '}';
  }
  out << ']';
}
}
namespace {
// Two profiles and a colour gradient under `key`: an appearance owner's life shaping
// ("particles3d_life": size, opacity, color) or a Trail's ("particles3d_trail": width,
// opacity, color).
bool read_shaping(const Json& node,std::string_view key,std::string_view first_key,std::vector<SplineProfilePoint>& first,
    std::vector<SplineProfilePoint>& second,std::vector<GradientStop>& gradient) {
  const auto* shaping=typed(node,key,Json::Kind::object);
  if(!shaping || !profile(shaping->member(first_key),first) || !profile(shaping->member("opacity"),second))return false;
  const auto* stops=typed(*shaping,"color",Json::Kind::array);
  if(!stops || stops->array.size()<2 || stops->array.size()>256)return false;
  gradient.clear();
  for(const auto& item:stops->array) {
    const auto* id=typed(item,"id",Json::Kind::string);
    const auto* offset=typed(item,"offset",Json::Kind::number);
    const auto* text=typed(item,"color",Json::Kind::string);
    if(!id || !offset || !text)return false;
    const auto color=detail::decoded_document_color(text->string);if(!color)return false;
    GradientStop stop{Uuid{id->string},offset->number,*color};
    // Interpolation and midpoint are written only when either is not the default.
    if(const auto* name=typed(item,"interpolation",Json::Kind::string)) {
      const auto interpolation=parse_gradient_stop_interpolation(name->string);
      if(!interpolation)return false;
      stop.interpolation=*interpolation;
    }
    if(const auto* midpoint=typed(item,"midpoint",Json::Kind::number)) {
      if(midpoint->number<kGradientMidpointMinimum || midpoint->number>kGradientMidpointMaximum)return false;
      stop.midpoint=midpoint->number;
    }
    gradient.push_back(std::move(stop));
  }
  return true;
}
void write_shaping(std::ostream& out,std::string_view key,std::string_view first_key,const std::vector<SplineProfilePoint>& first,
    const std::vector<SplineProfilePoint>& second,const std::vector<GradientStop>& gradient) {
  const auto precision=out.precision();out << std::setprecision(17) << ",\"" << key << "\":{\"" << first_key << "\":";
  profile(out,first);out << ",\"opacity\":";profile(out,second);
  out << ",\"color\":[";
  for(std::size_t i=0;i<gradient.size();++i) {
    if(i)out << ',';
    const auto& stop=gradient[i];
    out << "{\"id\":\"" << stop.id.text() << "\",\"offset\":" << stop.offset
        << ",\"color\":\"" << color_serialized(stop.color) << '"';
    if(stop.interpolation!=GradientStopInterpolation::linear || stop.midpoint!=0.5)
      out << ",\"interpolation\":\"" << gradient_stop_interpolation_name(stop.interpolation)
          << "\",\"midpoint\":" << stop.midpoint;
    out << '}';
  }
  out << "]}";out.precision(precision);
}
}
bool read_particle_look_life(const Json& node,Particle3DIntent& look) {
  if(look.role==Particle3DRole::trail) {
    if(!read_shaping(node,"particles3d_trail","width",look.trail_width_profile,look.trail_opacity_profile,look.trail_gradient))return false;
  } else if(!read_shaping(node,"particles3d_life","size",look.look_size_life,look.look_opacity_life,look.look_color_life))return false;
  return valid_particles_3d(look);
}
void write_particle_look_life(std::ostream& out,const Particle3DIntent& look) {
  if(look.role==Particle3DRole::trail)
    write_shaping(out,"particles3d_trail","width",look.trail_width_profile,look.trail_opacity_profile,look.trail_gradient);
  else write_shaping(out,"particles3d_life","size",look.look_size_life,look.look_opacity_life,look.look_color_life);
}
}
