#include "group_geometry_codec.hpp"
#include "particle_look_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/group_intent.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <ostream>

namespace vecto::core {
namespace {
const Json* member(const Json& object, std::string_view key, Json::Kind kind) {
  const auto* value = object.kind == Json::Kind::object ? object.member(key) : nullptr;
  return value && value->kind == kind ? value : nullptr;
}
bool attachment(const Json* value, PointAttachment& point) {
  if (!value) return false;
  const auto* object = member(*value, "object", Json::Kind::string);
  const auto* anchor = member(*value, "anchor", Json::Kind::string);
  const auto* semantic = member(*value, "semantic", Json::Kind::number);
  if (!object || !anchor || !semantic || !std::isfinite(semantic->number) || semantic->number < 0 ||
      semantic->number > std::numeric_limits<std::uint32_t>::max() || std::floor(semantic->number) != semantic->number)
    return false;
  if (!is_uuid_v7(object->string) || (!anchor->string.empty() && !is_uuid_v7(anchor->string))) return false;
  point = {Uuid{object->string}, Uuid{anchor->string}, std::uint32_t(semantic->number)};
  return true;
}
}
bool read_group_geometry(const Json& node, GroupIntent& group, std::string& error) {
  if(const auto* p=node.member("gltf_proxy")) {
    error="Invalid GLTF source binding";
    const auto* reference=member(*p,"reference",Json::Kind::string);
    const auto* revision=member(*p,"revision",Json::Kind::string);
    const auto* layout=member(*p,"layout",Json::Kind::string);
    const auto* index=member(*p,"node",Json::Kind::number);
    const auto digest=[](const auto* v) {return v && v->string.size()==64 &&
      v->string.find_first_not_of("0123456789abcdef")==std::string::npos;};
    if(!reference || !is_uuid_v7(reference->string) || !digest(revision) || !digest(layout) || !index ||
       !std::isfinite(index->number) || index->number<0 || index->number>=10000 || std::floor(index->number)!=index->number)return false;
    group.gltf_proxy=GltfProxy{Uuid{reference->string},revision->string,layout->string,std::size_t(index->number)};
  }
  if (const auto* p = node.member("particles3d_role")) {
    const auto role = std::ranges::find(kParticle3DRoles, p->string, &Particle3DRoleInfo::id);
    if (p->kind != Json::Kind::string || role == kParticle3DRoles.end()) {
      error = "Invalid 3D particle object role"; return false;
    }
    group.particles_3d.emplace().role = role->role;
    if((particle_3d_has_appearance(role->role) || role->role==Particle3DRole::trail) && !read_particle_look_life(node,*group.particles_3d)) {
      error="Invalid 3D particle appearance life profiles";return false;
    }
    if(const auto* target=node.member("particles3d_target")) {
      if(target->kind!=Json::Kind::string || (role->role!=Particle3DRole::change_group && role->role!=Particle3DRole::emitter) || !is_uuid_v7(target->string)) {
        error="Invalid 3D particle group reference";return false;
      }
      group.particles_3d->target=Uuid{target->string};
    }
    if(const auto* condition=node.member("particles3d_condition")) {
      if(condition->kind!=Json::Kind::string || role->role!=Particle3DRole::emitter || !is_uuid_v7(condition->string)) {
        error="Invalid 3D particle Condition reference";return false;
      }
      group.particles_3d->condition=Uuid{condition->string};
    }
    if(const auto* source=node.member("particles3d_source")) {
      if(source->kind!=Json::Kind::string || !particle_3d_emitter(role->role) || !is_uuid_v7(source->string)) {
        error="Invalid 3D particle emitter Source reference";return false;
      }
      group.particles_3d->source=Uuid{source->string};
    }
    for(const auto role_list:{Particle3DRole::avoid,Particle3DRole::surface_follow,Particle3DRole::form}) {
      const auto& list=*particle_3d_object_list(role_list);
      const auto* objects=node.member(list.json);
      if(!objects)continue;
      auto& listed=(*group.particles_3d).*list.member;
      if(objects->kind!=Json::Kind::array || role->role!=list.role || objects->array.size()>kParticle3DAvoidObjectLimit) {
        error="Invalid 3D particle "+std::string(list.noun)+" objects";return false;
      }
      for(const auto& object:objects->array) {
        const Uuid id{object.kind==Json::Kind::string?object.string:std::string{}};
        if(!is_uuid_v7(id.text()) || std::ranges::find(listed,id)!=listed.end()) {
          error="Invalid 3D particle "+std::string(list.noun)+" objects";return false;
        }
        listed.push_back(id);
      }
    }
  }
  if (const auto* s = node.member("selection_object")) {
    error = "Invalid Selection Object rules";
    const auto* include = member(*s, "include", Json::Kind::string);
    const auto* exclude = member(*s, "exclude", Json::Kind::string);
    if (!include || !exclude) return false;
    group.selection_object = SelectionObjectIntent{include->string, exclude->string};
    if (!valid_selection_group(group)) return false;
  }
  if (const auto* p = node.member("pattern")) {
    error = "Invalid pattern settings";
    auto& pattern = group.pattern.emplace();
    const auto* quality = member(*p, "quality", Json::Kind::string);
    const auto* lattice = member(*p, "lattice", Json::Kind::string);
    const auto* output = member(*p, "output", Json::Kind::string);
    if (!quality || !lattice || !output) return false;
    for (const auto& spec : kPatternNumbers) {
      const auto* n = member(*p, spec.property.substr(8), Json::Kind::number);
      if (!n) return false;
      pattern.*spec.member = n->number;
    }
    const auto q = parse_pattern_quality(quality->string);
    const auto l = parse_pattern_lattice(lattice->string);
    const auto o = parse_pattern_output(output->string);
    if (!q || !l || !o) return false;
    pattern.quality = *q; pattern.lattice = *l; pattern.output = *o;
    if (!valid_pattern(pattern)) return false;
  }
  if (const auto* d = node.member("dimension")) {
    error = "Invalid dimension attachments";
    if (d->kind != Json::Kind::object) return false;
    auto& dimension = group.dimension.emplace();
    if (!attachment(d->member("start"), dimension.start) || !attachment(d->member("end"), dimension.end) ||
        !valid_dimension(dimension)) return false;
  }
  error.clear();
  return true;
}
void write_dimension(std::ostream& out, const GroupIntent& group) {
  if(group.gltf_proxy) {
    const auto& p=*group.gltf_proxy;
    out << ",\"gltf_proxy\":{\"reference\":\"" << p.reference.text() << "\",\"revision\":\""
        << p.revision << "\",\"layout\":\"" << p.layout << "\",\"node\":" << p.node << '}';
  }
  if (!group.dimension) return;
  const auto write = [&](const PointAttachment& point) {
    out << "{\"object\":\"" << point.object.text() << "\",\"anchor\":\"" << point.anchor.text()
        << "\",\"semantic\":" << point.semantic << '}';
  };
  out << ",\"dimension\":{\"start\":"; write(group.dimension->start);
  out << ",\"end\":"; write(group.dimension->end); out << '}';
}
}
