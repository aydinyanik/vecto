#include "surface_material_codec.hpp"
#include "serialization_json_value.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/graph_shader.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/property_graph_node_kind.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <unordered_set>
namespace vecto::core {
namespace {
void text(std::ostream& out,const std::string& s) {
  out << '"';
  for(unsigned char c:s) {
    if(c=='"' || c=='\\')out << '\\' << char(c);
    else if(c<32) {const char* h="0123456789abcdef";out << "\\u00" << h[c>>4] << h[c&15];}
    else out << char(c);
  }
  out << '"';
}
bool string(const Json& j,const char* key,std::string& out) {
  const auto* v=j.member(key);if(!v || v->kind!=Json::Kind::string)return false;out=v->string;return true;
}
bool uuid(const Json& j,const char* key,Uuid& out,bool empty=false) {
  std::string s;if(!string(j,key,s) || (!is_uuid_v7(s) && !(empty && s.empty())))return false;
  out=Uuid(s);return true;
}
bool index(const Json& j,const char* key,std::size_t& out) {
  const auto* v=j.member(key);
  if(!v || v->kind!=Json::Kind::number || !std::isfinite(v->number) || v->number<0 ||
     v->number>10000000 || std::floor(v->number)!=v->number)return false;
  out=std::size_t(v->number);return true;
}
}
std::string encode_surface_materials(const DocumentSurfaceMaterials& store,const WriteMaterialTagFields& write_fields,
                                     const WriteMaterialGraph& write_graph) {
  std::ostringstream out;out << "{\"items\":[";
  bool first=true;
  for(const auto& m:store.items) {
    // The graph is stored like any other; an imported Material also keeps its import record
    // (reference, revision, index) for Reset to Imported.
    if(!first)out << ',';
    first=false;
    out << "{\"id\":";text(out,m.id.text());out << ",\"name\":";text(out,m.name);
    out << ",\"reference\":";text(out,m.reference.text());
    out << ",\"revision\":";text(out,m.source_revision);out << ",\"index\":" << m.source_index;
    if(m.graph && write_graph)write_graph(out,m);
    out << '}';
  }
  out << "],\"imported_references\":[";first=true;
  for(const auto& id:store.imported_references){if(!first)out << ',';first=false;text(out,id.text());}
  out << "],\"tags\":[";first=true;
  for(const auto& t:store.tags) {
    if(!first)out << ',';
    first=false;
    out << "{\"id\":";text(out,t.id.text());out << ",\"owner\":";text(out,t.owner.text());
    out << ",\"material\":";text(out,t.material.text());out << ",\"name\":";text(out,t.name);
    out << ",\"enabled\":" << (t.enabled?"true":"false");
    out << ",\"fields\":";write_fields(out,t);
    const auto& mapping=t.mapping;
    out << ",\"mapping\":[" << std::setprecision(17) << mapping.uv << ',' << mapping.offset[0] << ',' << mapping.offset[1]
        << ',' << mapping.scale[0] << ',' << mapping.scale[1] << ',' << mapping.rotation << ',' << mapping.wrap_u << ',' << mapping.wrap_v << ']';
    if(t.slot) {
      out << ",\"slot\":{\"reference\":";text(out,t.slot->reference.text());
      out << ",\"revision\":";text(out,t.slot->revision);
      out << ",\"node\":" << t.slot->node << ",\"primitive\":" << t.slot->primitive << '}';
    }
    out << '}';
  }
  out << "]}";return out.str();
}
bool decode_surface_materials(const Json& json,DocumentSurfaceMaterials& store,const ReadMaterialTagFields& read_fields,
                              const ReadMaterialGraph& read_graph) {
  const auto* items=json.member("items");const auto* tags=json.member("tags");
  if(!items || !tags || items->kind!=Json::Kind::array || tags->kind!=Json::Kind::array)return false;
  DocumentSurfaceMaterials next;std::unordered_set<Uuid> ids;
  const auto* imported=json.member("imported_references");
  if(!imported || imported->kind!=Json::Kind::array)return false;
  for(const auto& value:imported->array) {
    if(value.kind!=Json::Kind::string || !is_uuid_v7(value.string))return false;
    next.imported_references.emplace_back(value.string);
  }
  for(const auto& j:items->array) {
    SurfaceMaterial m;
    if(!uuid(j,"id",m.id) || !ids.insert(m.id).second || !string(j,"name",m.name) || m.name.empty() ||
       !uuid(j,"reference",m.reference,true) || !string(j,"revision",m.source_revision) ||
       (!m.reference.empty() && m.source_revision.size()!=64) || !index(j,"index",m.source_index))return false;
    // Every Material has a graph (shader-graph.md 4.2).
    if(!j.member("graph") || !read_graph || !read_graph(j,m))return false;
    next.items.push_back(std::move(m));
  }
  for(const auto& j:tags->array) {
    SurfaceMaterialTag t;
    const auto* enabled=j.member("enabled");
    if(!uuid(j,"id",t.id) || !ids.insert(t.id).second || !uuid(j,"owner",t.owner) ||
       !uuid(j,"material",t.material,true) || !string(j,"name",t.name) || t.name.empty() ||
       !enabled || enabled->kind!=Json::Kind::boolean)return false;
    t.enabled=enabled->boolean;
    const auto* mapping=j.member("mapping");
    if(!mapping || mapping->kind!=Json::Kind::array || mapping->array.size()!=8)return false;
    for(const auto& v:mapping->array)if(v.kind!=Json::Kind::number || !std::isfinite(v.number) || std::abs(v.number)>1000000)return false;
    const auto& a=mapping->array;
    for(unsigned i:{0U,6U,7U})if(std::floor(a[i].number)!=a[i].number)return false;
    t.mapping={int(a[0].number),{a[1].number,a[2].number},{a[3].number,a[4].number},a[5].number,int(a[6].number),int(a[7].number)};
    if(!valid_gltf_mapping(t.mapping))return false;
    if(const auto* slot=j.member("slot")) {
      SurfaceSlot s;
      if(!uuid(*slot,"reference",s.reference) || !string(*slot,"revision",s.revision) || s.revision.size()!=64 ||
         !index(*slot,"node",s.node) || !index(*slot,"primitive",s.primitive))return false;
      t.slot=std::move(s);
    }
    for(const auto& previous:next.tags)if(previous.owner==t.owner && previous.slot==t.slot)return false;
    if(!read_fields(j.member("fields"),t))return false;
    next.tags.push_back(std::move(t));
  }
  store=std::move(next);return true;
}
void upgrade_primitive_double_sided(Document& document, std::span<const Uuid> primitives) {
  std::unordered_set<std::string> upgraded;
  for(const auto& primitive:primitives) {
    const auto material=document.surface_materials.resolve_object(primitive).material;
    if(material.empty() || !upgraded.insert(material.text()).second)continue;
    auto* graph=document.surface_materials.mutable_graph(material);
    if(!graph)continue;
    const auto output=std::ranges::find(graph->nodes,PropertyGraphNodeKind::shader_output,&PropertyGraphNode::kind);
    if(output==graph->nodes.end())continue;
    (void)set_graph_shader_value(*output,kShaderDoubleSided,true);
    const auto property=graph_parameter_property(graph->id,output->id,kShaderDoubleSided);
    const auto* track=document.find_base_animation_track(material,property);
    if(!track)continue;
    const auto id=track->id;
    auto& tracks=document.mutable_animation_tracks_holding(id);
    const auto stored=std::ranges::find(tracks,id,&AnimationTrack::id);
    if(stored==tracks.end())continue;
    for(auto& key:stored->keys)key.value=true;
  }
}
}
