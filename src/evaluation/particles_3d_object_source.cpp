#include "particles_3d_object_source.hpp"
#include "particles_3d_object_color.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/gltf_spatial.hpp"
#include "vecto/core/gltf_time_map.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <list>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace vecto::core {
namespace {
const ImageIntent* model(const Document& document,const Uuid& source) {
  const auto* image=document.raster.find_image(source);
  return image && !image->video && image->gltf && image->gltf_source?image:nullptr;
}
// The model's node visibility below the model itself: hiding the model (to show only its
// particles) keeps its births, a hidden or disabled node inside it does not birth.
std::vector<bool> node_visibility(const Document& document,const ImageIntent& image) {
  std::vector<bool> visible(image.gltf_source->nodes.size(),true);
  for(const auto& group:document.groups())if(group.gltf_proxy && group.gltf_proxy->reference==image.id) {
    const auto& proxy=*group.gltf_proxy;
    if(proxy.revision!=image.digest || proxy.node>=visible.size())
      throw std::runtime_error("GLTF hierarchy binding revision is unavailable; Update or Relink");
    bool shown=true,decided=false;
    for(auto id=std::optional{group.id};id && *id!=image.id;id=document.parent_of(*id)) {
      shown=shown && document.enabled_of(*id).value_or(false);
      const auto value=document.visibility_of(*id);
      if(!decided && value && *value!=Visibility::inherit){decided=true;shown=shown && *value==Visibility::on;}
    }
    visible[proxy.node]=shown;
  }
  return visible;
}
std::optional<std::size_t> clip_of(const GltfReferenceIntent& settings,const GltfSource& source) {
  if(settings.clip<0 || std::size_t(settings.clip)>=source.clips.size())return std::nullopt;
  return std::size_t(settings.clip);
}
// The visible scene mesh nodes, in node order, with their palette (one matrix per joint of a
// skin, else one per node) and morph-weight slots. Table and pose both follow it.
struct Layout final {
  std::vector<std::size_t> nodes;
  std::vector<std::uint32_t> palette_base, weight_base, weight_count;
  std::uint32_t palettes{}, weights{};
};
Layout layout(const GltfSource& source,const GltfReferenceIntent& settings,const std::vector<bool>& visible) {
  Layout result;
  if(settings.scene<0 || std::size_t(settings.scene)>=source.scenes.size())return result;
  const auto& roots=source.scenes[std::size_t(settings.scene)].roots;
  for(std::size_t i=0;i<source.nodes.size();++i) {
    const auto& node=source.nodes[i];
    if(!node.mesh || (i<visible.size() && !visible[i]))continue;
    bool scene=false;
    for(auto at=std::optional{i};at && !scene;at=source.nodes.at(*at).parent)scene=std::ranges::find(roots,*at)!=roots.end();
    if(!scene)continue;
    std::size_t morphs{};
    for(const auto& primitive:source.meshes.at(*node.mesh).primitives)morphs=std::max(morphs,primitive.morphs.size());
    result.nodes.push_back(i);result.palette_base.push_back(result.palettes);
    result.weight_base.push_back(result.weights);result.weight_count.push_back(std::uint32_t(morphs));
    result.palettes+=std::uint32_t(node.skin?source.skins.at(*node.skin).joints.size():1);
    result.weights+=std::uint32_t(morphs);
  }
  return result;
}
std::vector<SpatialMatrix> palette(const GltfSource& source,const Layout& layout,const GltfPose& pose) {
  std::vector<SpatialMatrix> result;result.reserve(layout.palettes);
  for(const auto node:layout.nodes) {
    const auto base=compose(gltf_source_to_spatial(),SpatialMatrix{pose.world.at(node)});
    if(source.nodes[node].skin)for(const auto& joint:gltf_skin_palette(source,pose,node))result.push_back(compose(base,SpatialMatrix{joint}));
    else result.push_back(base);
  }
  return result;
}
std::vector<double> weights(const Layout& layout,const GltfPose& pose) {
  std::vector<double> result;result.reserve(layout.weights);
  for(std::size_t k=0;k<layout.nodes.size();++k) {
    const auto& values=pose.weights.at(layout.nodes[k]);
    for(std::uint32_t j=0;j<layout.weight_count[k];++j)result.push_back(j<values.size()?values[j]:0.);
  }
  return result;
}
using Point=std::array<double,3>;
Point sub(Point a,Point b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
double length(Point a){return std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);}
Point cross(Point a,Point b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}

struct Part final {
  std::uint32_t vertex_base{}, vertex_count{}, palette_base{}, skin_base{UINT32_MAX}, morph_offset{}, morph_count{}, weight_base{}, node{};
  std::size_t source_node{}, source_primitive{};
  const GltfPrimitive* primitive{};
};
using Entry=Particle3DObjectEntry;
// The header of a kind-3 table with `n` entries (words 12-15 zero); returns the offset of its
// morph deltas, which follow the parts, vertices and skins.
std::size_t header(std::vector<std::uint32_t>& out,std::size_t n,Particle3DObjectEmit emit,std::size_t parts,std::size_t vertices,
    std::size_t skinned,std::uint32_t palettes,std::uint32_t weights,const Point& centre) {
  const auto part_offset=kParticleObjectHeaderWords+n*kParticleObjectEntryWords;
  const auto vertex_offset=part_offset+parts*kParticleObjectPartWords;
  const auto skin_offset=vertex_offset+vertices*kParticleObjectVertexWords;
  out.push_back(std::uint32_t(n));out.push_back(3U);out.push_back(std::uint32_t(emit));
  out.push_back(std::uint32_t(part_offset));out.push_back(std::uint32_t(vertex_offset));out.push_back(std::uint32_t(skin_offset));
  out.push_back(palettes);out.push_back(weights);
  for(const double value:centre)out.push_back(std::bit_cast<std::uint32_t>(float(value)));
  out.push_back(std::uint32_t(parts));out.insert(out.end(),4,0U);
  return skin_offset+skinned*kParticleObjectSkinWords;
}
// Volume births (Emit From Volume): their words and fill, and the reference pose (pose-word
// layout, equal ends) the kernel un-poses the samples by.
struct VolumeTail final {
  Particle3DVolumeWords words;
  Particle3DObjectFill fill{};
  std::vector<std::uint32_t> reference;
};
template<class Tail> std::shared_ptr<Particle3DShapeSource> finish_volume(const VolumeTail& volume,std::size_t parts,std::size_t vertices,
    std::size_t skinned,std::uint32_t palettes,std::uint32_t weights,std::uint64_t digest,std::size_t words,const Tail& tail) {
  auto result=std::make_shared<Particle3DShapeSource>();result->digest=digest;
  auto& out=result->words;out.reserve(words);
  const auto morph_offset=header(out,volume.words.count,Particle3DObjectEmit::volume,parts,vertices,skinned,palettes,weights,volume.words.centre);
  out[13]=std::uint32_t(volume.fill);out[14]=volume.words.fast;
  out.insert(out.end(),volume.words.entries.begin(),volume.words.entries.end());
  tail(out,morph_offset);
  out[12]=std::uint32_t(out.size());out.insert(out.end(),volume.words.section.begin(),volume.words.section.end());
  out[15]=std::uint32_t(out.size());out.insert(out.end(),volume.reference.begin(),volume.reference.end());
  return result;
}
// Words of a Volume table beyond its fixed part: entries, section and reference pose.
std::size_t volume_words(const VolumeTail& volume) {
  return volume.words.entries.size()+volume.words.section.size()+volume.reference.size();
}
// The header and alias-sampled entries of a kind-3 table over `list`, then `tail` appends the
// parts, vertices, skins and morph deltas (it gets the morph offset). nullptr without measure.
template<class Tail> std::shared_ptr<Particle3DShapeSource> finish(std::vector<Entry>& list,Particle3DObjectEmit emit,
    std::size_t parts,std::size_t vertices,std::size_t skinned,std::uint32_t palettes,std::uint32_t weights,
    std::uint64_t digest,std::size_t words,const Tail& tail) {
  double total{};for(const auto& entry:list)total+=std::isfinite(entry.measure)?entry.measure:0.;
  if(list.empty() || !(total>0) || !std::isfinite(total))return nullptr;
  // A face or edge degenerate in the reference pose may open up later: it keeps a small share.
  const double floor=1e-4*total/double(list.size());
  total=0;Point centre{};
  for(auto& entry:list) {
    entry.measure=std::isfinite(entry.measure)?std::max(entry.measure,floor):floor;total+=entry.measure;
    for(unsigned c=0;c<3;++c)centre[c]+=entry.measure*entry.centre[c];
  }
  // Vose alias table: each slot keeps its own entry with `probability`, else `alias`.
  const auto n=list.size();std::vector<double> scaled(n);std::vector<std::uint32_t> alias(n),small,large;
  for(std::size_t i=0;i<n;++i){scaled[i]=list[i].measure*double(n)/total;(scaled[i]<1?small:large).push_back(std::uint32_t(i));alias[i]=std::uint32_t(i);}
  while(!small.empty() && !large.empty()) {
    const auto s=small.back(),l=large.back();small.pop_back();
    alias[s]=l;scaled[l]-=1-scaled[s];
    if(scaled[l]<1){large.pop_back();small.push_back(l);}
  }
  for(const auto i:large)scaled[i]=1;
  for(const auto i:small)scaled[i]=1;
  auto result=std::make_shared<Particle3DShapeSource>();result->digest=digest;
  auto& out=result->words;out.reserve(words);
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  for(auto& value:centre)value/=total;
  const auto morph_offset=header(out,n,emit,parts,vertices,skinned,palettes,weights,centre);
  for(std::size_t i=0;i<n;++i) {
    const auto& entry=list[i];put(scaled[i]);out.push_back(alias[i]);out.push_back(entry.part);
    out.insert(out.end(),entry.vertex.begin(),entry.vertex.end());put(entry.measure);
  }
  tail(out,morph_offset);
  return result;
}

// The parts, rest vertices, skins and morph deltas of a model table, after its entries.
void write_parts(const std::vector<Part>& parts,std::vector<std::uint32_t>& out,std::size_t morph_offset) {
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  for(const auto& part:parts) {
    out.push_back(part.vertex_base);out.push_back(part.vertex_count);out.push_back(part.palette_base);out.push_back(part.skin_base);
    out.push_back(std::uint32_t(morph_offset+part.morph_offset));out.push_back(part.morph_count);out.push_back(part.weight_base);out.push_back(0U);
  }
  for(const auto& part:parts)for(const auto& vertex:part.primitive->vertices) {
    for(const auto value:vertex.position)put(value);
    for(const auto value:vertex.normal)put(value);
  }
  for(const auto& part:parts)if(part.skin_base!=UINT32_MAX)for(const auto& vertex:part.primitive->vertices) {
    out.push_back(std::uint32_t(vertex.joints[0])|std::uint32_t(vertex.joints[1])<<16);
    out.push_back(std::uint32_t(vertex.joints[2])|std::uint32_t(vertex.joints[3])<<16);
    for(const auto value:vertex.weights)put(value);
  }
  for(const auto& part:parts)for(std::uint32_t m=0;m<part.morph_count;++m) {
    const auto& delta=part.primitive->morphs[m].position;
    for(std::uint32_t v=0;v<part.vertex_count;++v)for(unsigned c=0;c<3;++c)put(v<delta.size()?delta[v][c]:0.f);
  }
}

// Inherit Color (4.2): each part's colour block and vertex UVs and colours after the table,
// named by the part's spare word.
void append_colors(Particle3DShapeSource& table,const std::vector<Part>& parts,
    const std::vector<std::vector<Particle3DPartColor>>& colors,std::size_t maximum_bytes) {
  std::size_t words=table.words.size();
  for(const auto& part:parts)words+=kParticleObjectColorWords+std::size_t(part.vertex_count)*kParticleObjectColorVertexWords;
  if(words>UINT32_MAX || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Object emission needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of birth table with Inherit Color; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
  table.words.reserve(words);
  const auto part_offset=table.words.at(3);
  for(std::size_t p=0;p<parts.size();++p) {
    const auto& part=parts[p];
    const auto& color=colors.at(part.source_node).at(part.source_primitive);
    const auto block=particle_3d_color_block(table,color);
    for(const auto& vertex:part.primitive->vertices)particle_3d_color_vertex(table.words,vertex.uv[color.uv],vertex.color);
    table.words.at(part_offset+p*kParticleObjectPartWords+7)=block;
  }
}

// Vertex `v` of `part` in the model's spatial frame, morphed by `morph` and placed by its
// palette entry or skin blend.
Point posed_vertex(const Part& part,std::uint32_t v,const std::vector<SpatialMatrix>& matrices,const std::vector<double>& morph) {
  const auto& vertex=part.primitive->vertices[v];
  Point rest{vertex.position[0],vertex.position[1],vertex.position[2]};
  for(std::uint32_t m=0;m<part.morph_count;++m)if(const auto& delta=part.primitive->morphs[m].position;v<delta.size())
    for(unsigned c=0;c<3;++c)rest[c]+=morph[part.weight_base+m]*delta[v][c];
  std::array<double,12> blend{};
  if(part.skin_base==UINT32_MAX)std::copy_n(matrices.at(part.palette_base).m.begin(),12,blend.begin());
  else for(unsigned j=0;j<4;++j)if(vertex.weights[j]!=0) {
    const auto& joint=matrices.at(part.palette_base+vertex.joints[j]).m;
    for(unsigned i=0;i<12;++i)blend[i]+=vertex.weights[j]*joint[i];
  }
  Point out{};
  for(unsigned r=0;r<3;++r)out[r]=blend[4*r]*rest[0]+blend[4*r+1]*rest[1]+blend[4*r+2]*rest[2]+blend[4*r+3];
  return out;
}
std::shared_ptr<Particle3DShapeSource> build(const GltfSource& source,const GltfReferenceIntent& settings,
    const std::vector<bool>& visible,Particle3DObjectEmit emit,const Particle3DObjectVolume& volume,std::uint64_t digest,
    std::size_t maximum_bytes,const std::vector<std::vector<Particle3DPartColor>>* colors) {
  const auto plan=layout(source,settings,visible);
  // Parts, and the table size before anything large is allocated.
  std::vector<Part> parts;std::size_t vertices{},skinned{},morph_words{},entries{};
  for(std::size_t k=0;k<plan.nodes.size();++k) {
    const auto& node=source.nodes[plan.nodes[k]];
    const auto& primitives=source.meshes.at(*node.mesh).primitives;
    for(std::size_t index=0;index<primitives.size();++index) {
      const auto& primitive=primitives[index];
      if(primitive.vertices.empty() || primitive.indices.size()<3)continue;
      Part part;part.vertex_base=std::uint32_t(vertices);part.vertex_count=std::uint32_t(primitive.vertices.size());
      part.source_node=plan.nodes[k];part.source_primitive=index;
      part.palette_base=plan.palette_base[k];part.weight_base=plan.weight_base[k];part.primitive=&primitive;part.node=std::uint32_t(k);
      if(node.skin && primitive.has_skin_attributes) {
        const auto joints=source.skins.at(*node.skin).joints.size();
        for(const auto& vertex:primitive.vertices)for(unsigned j=0;j<4;++j)if(vertex.weights[j]!=0 && vertex.joints[j]>=joints)
          throw std::runtime_error("glTF vertex joint is outside its skin");
        part.skin_base=std::uint32_t(skinned);skinned+=primitive.vertices.size();
      }
      part.morph_count=std::uint32_t(std::min<std::size_t>(primitive.morphs.size(),plan.weight_count[k]));
      part.morph_offset=std::uint32_t(morph_words);morph_words+=std::size_t(part.morph_count)*primitive.vertices.size()*3;
      vertices+=primitive.vertices.size();
      const auto triangles=primitive.indices.size()/3;
      entries+=emit==Particle3DObjectEmit::vertices?primitive.vertices.size():emit==Particle3DObjectEmit::edges?3*triangles:triangles;
      parts.push_back(part);
    }
  }
  if(parts.empty() || !entries)return nullptr;
  const bool filled=emit==Particle3DObjectEmit::volume;
  const auto words=kParticleObjectHeaderWords+(filled?0:entries)*kParticleObjectEntryWords+parts.size()*kParticleObjectPartWords+
      vertices*kParticleObjectVertexWords+skinned*kParticleObjectSkinWords+morph_words;
  if(words>UINT32_MAX || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Object emission needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
  // Measures come from the reference pose: the clip's first frame, or the base pose.
  const auto clip=clip_of(settings,source);
  const auto pose=sample_gltf_pose(source,clip,clip?source.clips[*clip].start:0.);
  const auto matrices=palette(source,plan,pose);const auto morph=weights(plan,pose);
  std::vector<Point> posed(vertices);
  for(const auto& part:parts)for(std::uint32_t v=0;v<part.vertex_count;++v)
    posed[part.vertex_base+v]=posed_vertex(part,v,matrices,morph);
  const auto parts_tail=[&](std::vector<std::uint32_t>& out,std::size_t morph_offset){write_parts(parts,out,morph_offset);};
  if(filled) {
    // Each node's meshes close one surface; samples bind to the vertices nearby.
    Particle3DVolumeMesh mesh;mesh.positions=std::move(posed);mesh.parts.resize(vertices);
    for(std::uint32_t p=0;p<parts.size();++p) {
      const auto& part=parts[p];const auto& indices=part.primitive->indices;
      std::fill_n(mesh.parts.begin()+std::ptrdiff_t(part.vertex_base),part.vertex_count,p);
      for(std::size_t t=0;t+2<indices.size();t+=3) {
        const std::array<std::uint32_t,3> tri{indices[t],indices[t+1],indices[t+2]};
        if(std::ranges::any_of(tri,[&](std::uint32_t i){return i>=part.vertex_count;}))
          throw std::runtime_error("glTF triangle index is outside its primitive");
        mesh.triangles.push_back({part.vertex_base+tri[0],part.vertex_base+tri[1],part.vertex_base+tri[2]});
        mesh.groups.push_back(part.node);
      }
    }
    auto words_filled=particle_3d_volume_words(mesh,volume,maximum_bytes-words*sizeof(std::uint32_t));
    if(!words_filled)return nullptr;
    VolumeTail tail{.words=std::move(*words_filled),.fill=volume.fill,.reference={}};
    const auto put=[&](double value){tail.reference.push_back(std::bit_cast<std::uint32_t>(float(value)));};
    tail.reference.push_back(plan.palettes);tail.reference.push_back(plan.weights);put(0);put(0);
    for(unsigned end=0;end<2;++end)for(const auto& matrix:matrices)for(unsigned i=0;i<kParticleObjectPaletteWords;++i)put(matrix.m[i]);
    for(unsigned end=0;end<2;++end)for(const double value:morph)put(value);
    const auto total=words+volume_words(tail);
    if(total>UINT32_MAX || total*sizeof(std::uint32_t)>maximum_bytes)
      throw std::runtime_error("3D particle Object emission needs "+std::to_string(total*sizeof(std::uint32_t))+
          " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
    auto table=finish_volume(tail,parts.size(),vertices,skinned,plan.palettes,plan.weights,digest,total,parts_tail);
    if(table && colors)append_colors(*table,parts,*colors,maximum_bytes);
    return table;
  }
  std::vector<Entry> list;list.reserve(entries);
  for(std::uint32_t p=0;p<parts.size();++p) {
    const auto& part=parts[p];const auto& indices=part.primitive->indices;
    const auto at=[&](std::uint32_t local){return posed[part.vertex_base+local];};
    if(emit==Particle3DObjectEmit::vertices) {
      for(std::uint32_t v=0;v<part.vertex_count;++v)list.push_back({p,{part.vertex_base+v,0,0},1.,at(v)});
      continue;
    }
    std::unordered_set<std::uint64_t> edges;
    for(std::size_t t=0;t+2<indices.size();t+=3) {
      const std::array<std::uint32_t,3> tri{indices[t],indices[t+1],indices[t+2]};
      if(std::ranges::any_of(tri,[&](std::uint32_t i){return i>=part.vertex_count;}))
        throw std::runtime_error("glTF triangle index is outside its primitive");
      if(emit==Particle3DObjectEmit::surface) {
        const auto a=at(tri[0]),b=at(tri[1]),c=at(tri[2]);
        list.push_back({p,{part.vertex_base+tri[0],part.vertex_base+tri[1],part.vertex_base+tri[2]},
            .5*length(cross(sub(b,a),sub(c,a))),{(a[0]+b[0]+c[0])/3,(a[1]+b[1]+c[1])/3,(a[2]+b[2]+c[2])/3}});
        continue;
      }
      for(unsigned e=0;e<3;++e) {
        const auto i=tri[e],j=tri[(e+1)%3];
        if(i==j || !edges.insert(std::uint64_t(std::min(i,j))<<32|std::max(i,j)).second)continue;
        const auto a=at(i),b=at(j);
        list.push_back({p,{part.vertex_base+i,part.vertex_base+j,0},length(sub(b,a)),{(a[0]+b[0])/2,(a[1]+b[1])/2,(a[2]+b[2])/2}});
      }
    }
  }
  auto table=finish(list,emit,parts.size(),vertices,skinned,plan.palettes,plan.weights,digest,words,parts_tail);
  if(table && colors)append_colors(*table,parts,*colors,maximum_bytes);
  return table;
}
// Tables retained across frame builds, keyed by the model revision (held here) and what
// selects its meshes.
struct Retained final {
  std::shared_ptr<const GltfSource> source;
  std::int64_t scene{}, clip{};
  std::vector<bool> visible;
  Particle3DObjectEmit emit{};
  Particle3DObjectVolume volume;
  std::uint64_t colors{}; // Digest of the part colours (Inherit Color); 0 without.
  std::shared_ptr<const Particle3DShapeSource> table;
};
struct Store final { std::mutex mutex; std::list<Retained> entries; };
Store& store() { static Store value; return value; }
constexpr std::size_t kRetainedTables=4;
} // namespace

bool particle_3d_object_model(const Document& document,const Uuid& source) {return model(document,source)!=nullptr;}

std::shared_ptr<const Particle3DShapeSource> particle_3d_object_source(const Document& document,const Uuid& source,
    Particle3DObjectEmit emit,const Particle3DObjectVolume& requested,bool inherit_color,std::size_t maximum_bytes) {
  const auto* image=model(document,source);if(!image)return nullptr;
  const auto volume=emit==Particle3DObjectEmit::volume?requested:Particle3DObjectVolume{};
  const auto& settings=*image->gltf;auto visible=node_visibility(document,*image);
  std::vector<std::vector<Particle3DPartColor>> colors;std::uint64_t color_digest{};
  if(inherit_color) {
    colors=particle_3d_model_colors(document,*image);
    ContentHasher hash;hash << std::string_view("object_colors") << colors.size();
    for(const auto& node:colors){hash << node.size();for(const auto& color:node)hash_particle_3d_color(hash,color);}
    color_digest=hash.finish().low|1U;
  }
  const auto matches=[&](const Retained& entry) {
    return entry.source==image->gltf_source && entry.scene==settings.scene && entry.clip==settings.clip &&
        entry.visible==visible && entry.emit==emit && entry.volume==volume && entry.colors==color_digest;
  };
  {
    auto& retained=store();std::lock_guard lock(retained.mutex);
    for(auto it=retained.entries.begin();it!=retained.entries.end();++it)if(matches(*it)) {
      retained.entries.splice(retained.entries.begin(),retained.entries,it);
      if(retained.entries.front().table && retained.entries.front().table->words.size()*sizeof(std::uint32_t)>maximum_bytes)
        throw std::runtime_error("3D particle Object emission needs more birth table than the simulation input limit leaves.");
      return retained.entries.front().table;
    }
  }
  ContentHasher hash;hash << std::string_view("object_source") << image->gltf_source->fingerprint << settings.scene << settings.clip
      << std::uint32_t(emit) << std::uint32_t(volume.fill) << volume.spacing << visible.size() << color_digest;
  for(const bool value:visible)hash << value;
  auto table=build(*image->gltf_source,settings,visible,emit,volume,hash.finish().low,maximum_bytes,inherit_color?&colors:nullptr);
  auto& retained=store();std::lock_guard lock(retained.mutex);
  retained.entries.push_front({image->gltf_source,settings.scene,settings.clip,std::move(visible),emit,volume,color_digest,table});
  if(retained.entries.size()>kRetainedTables)retained.entries.pop_back();
  return table;
}

std::shared_ptr<const Particle3DShapeSource> particle_3d_object_pose(const Document& document,const Uuid& source,
    double start,double end,const std::shared_ptr<const Particle3DShapeSource>& previous) {
  const auto* image=model(document,source);if(!image)return nullptr;
  const auto& model_source=*image->gltf_source;const auto& settings=*image->gltf;
  const auto plan=layout(model_source,settings,node_visibility(document,*image));
  const auto clip=clip_of(settings,model_source);
  const auto first=sample_gltf_pose(model_source,clip,gltf_source_time(document,*image,start));
  const auto last=sample_gltf_pose(model_source,clip,gltf_source_time(document,*image,end));
  auto result=std::make_shared<Particle3DShapeSource>();auto& out=result->words;
  out.reserve(kParticleObjectPoseHeaderWords+2*(std::size_t(plan.palettes)*kParticleObjectPaletteWords+plan.weights));
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  out.push_back(plan.palettes);out.push_back(plan.weights);put(start);put(end);
  for(const auto* pose:{&first,&last})for(const auto& matrix:palette(model_source,plan,*pose))
    for(unsigned i=0;i<kParticleObjectPaletteWords;++i)put(matrix.m[i]);
  for(const auto* pose:{&first,&last})for(const double value:weights(plan,*pose))put(value);
  // A model holding still over the step needs no times: the previous step's pose serves.
  const auto half=(out.size()-kParticleObjectPoseHeaderWords-2*std::size_t(plan.weights))/2;
  const auto palettes=out.begin()+kParticleObjectPoseHeaderWords;
  const bool still=std::equal(palettes,palettes+std::ptrdiff_t(half),palettes+std::ptrdiff_t(half)) &&
      std::equal(out.end()-2*std::ptrdiff_t(plan.weights),out.end()-std::ptrdiff_t(plan.weights),out.end()-std::ptrdiff_t(plan.weights));
  if(still && previous && previous->words.size()==out.size() &&
      std::equal(out.begin()+kParticleObjectPoseHeaderWords,out.end(),previous->words.begin()+kParticleObjectPoseHeaderWords))
    return previous;
  ContentHasher hash;hash << std::string_view("object_pose") << out.size();
  for(const auto word:out)hash << word;
  result->digest=hash.finish().low;
  return result;
}
std::optional<Particle3DModelSurface> particle_3d_model_surface(const Document& document,const Uuid& source,double seconds) {
  const auto* image=model(document,source);if(!image)return std::nullopt;
  const auto shared=image->gltf_source;const auto& settings=*image->gltf;
  const auto visible=node_visibility(document,*image);
  auto plan=layout(*shared,settings,visible);
  const auto pose=sample_gltf_pose(*shared,clip_of(settings,*shared),gltf_source_time(document,*image,seconds));
  auto matrices=palette(*shared,plan,pose);auto morph=weights(plan,pose);
  ContentHasher hash;hash << std::string_view("model_surface") << shared->fingerprint << settings.scene << visible.size();
  for(const bool value:visible)hash << value;
  for(const auto& matrix:matrices)for(const double value:matrix.m)hash << value;
  for(const double value:morph)hash << value;
  Particle3DModelSurface result;
  result.digest=hash.finish().low;
  result.mesh=[shared,plan=std::move(plan),matrices=std::move(matrices),morph=std::move(morph)] {
    Particle3DSurfaceMesh mesh;
    for(std::size_t k=0;k<plan.nodes.size();++k) {
      const auto& node=shared->nodes[plan.nodes[k]];
      for(const auto& primitive:shared->meshes.at(*node.mesh).primitives) {
        if(primitive.vertices.empty() || primitive.indices.size()<3)continue;
        if(primitive.vertices.size()>=UINT32_MAX-mesh.positions.size())throw std::runtime_error("3D particle Avoid model mesh is too large.");
        Part part;part.vertex_base=std::uint32_t(mesh.positions.size());part.vertex_count=std::uint32_t(primitive.vertices.size());
        part.palette_base=plan.palette_base[k];part.weight_base=plan.weight_base[k];part.primitive=&primitive;
        // posed_vertex reads only whether the part is skinned.
        if(node.skin && primitive.has_skin_attributes)part.skin_base=0;
        part.morph_count=std::uint32_t(std::min<std::size_t>(primitive.morphs.size(),plan.weight_count[k]));
        for(std::uint32_t v=0;v<part.vertex_count;++v)mesh.positions.push_back(posed_vertex(part,v,matrices,morph));
        for(std::size_t t=0;t+2<primitive.indices.size();t+=3) {
          const std::array<std::uint32_t,3> triangle{primitive.indices[t],primitive.indices[t+1],primitive.indices[t+2]};
          if(std::ranges::any_of(triangle,[&](std::uint32_t i){return i>=part.vertex_count;}))
            throw std::runtime_error("glTF triangle index is outside its primitive");
          mesh.triangles.push_back({part.vertex_base+triangle[0],part.vertex_base+triangle[1],part.vertex_base+triangle[2]});
          mesh.pieces.push_back(std::uint32_t(k));
        }
      }
    }
    return mesh;
  };
  return result;
}

std::optional<Particle3DModelRig> particle_3d_model_rig(const Document& document,const Uuid& source) {
  const auto* image=model(document,source);if(!image)return std::nullopt;
  const auto shared=image->gltf_source;const auto& settings=*image->gltf;
  const auto visible=node_visibility(document,*image);
  ContentHasher hash;hash << std::string_view("model_rig") << shared->fingerprint << settings.scene << visible.size();
  for(const bool value:visible)hash << value;
  Particle3DModelRig result;
  result.digest=hash.finish().low;
  result.rig=[shared,plan=layout(*shared,settings,visible)] {
    Particle3DSurfaceRig rig;rig.palettes=plan.palettes;rig.weights=plan.weights;
    for(std::size_t k=0;k<plan.nodes.size();++k) {
      const auto& node=shared->nodes[plan.nodes[k]];
      for(const auto& primitive:shared->meshes.at(*node.mesh).primitives) {
        if(primitive.vertices.empty() || primitive.indices.size()<3)continue;
        if(primitive.vertices.size()>=UINT32_MAX-rig.rest.size())throw std::runtime_error("3D particle surface model mesh is too large.");
        Particle3DSurfaceRig::Part part;
        part.palette_base=plan.palette_base[k];part.weight_base=plan.weight_base[k];part.piece=std::uint32_t(k);
        part.skinned=node.skin && primitive.has_skin_attributes;
        part.morph_count=std::uint32_t(std::min<std::size_t>(primitive.morphs.size(),plan.weight_count[k]));
        part.vertex_base=std::uint32_t(rig.rest.size());part.vertex_count=std::uint32_t(primitive.vertices.size());
        for(const auto& vertex:primitive.vertices) {
          rig.rest.push_back(vertex.position);
          rig.joints.push_back(part.skinned?vertex.joints:std::array<std::uint16_t,4>{});
          rig.skin.push_back(part.skinned?vertex.weights:std::array<float,4>{});
        }
        for(std::uint32_t m=0;m<part.morph_count;++m) {
          const auto& delta=primitive.morphs[m].position;
          for(std::uint32_t v=0;v<part.vertex_count;++v)rig.morphs.push_back(v<delta.size()?delta[v]:std::array<float,3>{});
        }
        for(std::size_t t=0;t+2<primitive.indices.size();t+=3) {
          const std::array<std::uint32_t,3> triangle{primitive.indices[t],primitive.indices[t+1],primitive.indices[t+2]};
          if(std::ranges::any_of(triangle,[&](std::uint32_t i){return i>=part.vertex_count;}))
            throw std::runtime_error("glTF triangle index is outside its primitive");
          rig.triangles.push_back({part.vertex_base+triangle[0],part.vertex_base+triangle[1],part.vertex_base+triangle[2]});
        }
        rig.parts.push_back(part);
      }
    }
    return rig;
  };
  return result;
}

namespace {
// Inherit Color on a rigid table: one untextured colour block with each vertex's colour.
template<class Refuse> std::shared_ptr<Particle3DShapeSource> rigid_colors(std::shared_ptr<Particle3DShapeSource> table,
    const std::vector<std::array<float,4>>& colors,const Refuse& refuse) {
  if(!table || colors.empty())return table;
  refuse(table->words.size()+kParticleObjectColorWords+colors.size()*kParticleObjectColorVertexWords);
  const auto block=particle_3d_color_block(*table,{});
  for(const auto& color:colors)particle_3d_color_vertex(table->words,{0,0},color);
  table->words.at(table->words.at(3)+7)=block;
  return table;
}
} // namespace
std::shared_ptr<const Particle3DShapeSource> particle_3d_rigid_object_table(Particle3DRigidObject object,
    Particle3DObjectEmit emit,const Particle3DObjectVolume& volume,std::uint64_t digest,std::size_t maximum_bytes) {
  const auto vertices=object.positions.size();
  if(object.normals.size()!=vertices || (!object.colors.empty() && object.colors.size()!=vertices) || vertices>=UINT32_MAX)throw std::runtime_error("3D particle Object mesh is malformed.");
  const bool filled=emit==Particle3DObjectEmit::volume;
  const auto words=kParticleObjectHeaderWords+(filled?0:object.entries.size())*kParticleObjectEntryWords+kParticleObjectPartWords+
      vertices*kParticleObjectVertexWords;
  const auto refuse=[&](std::size_t total) {
    if(total>UINT32_MAX || total*sizeof(std::uint32_t)>maximum_bytes)
      throw std::runtime_error("3D particle Object emission needs "+std::to_string(total*sizeof(std::uint32_t))+
          " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
  };
  refuse(words);
  const auto tail=[&](std::vector<std::uint32_t>& out,std::size_t morph_offset) {
    out.push_back(0U);out.push_back(std::uint32_t(vertices));out.push_back(0U);out.push_back(UINT32_MAX);
    out.push_back(std::uint32_t(morph_offset));out.insert(out.end(),3,0U);
    for(std::size_t v=0;v<vertices;++v) {
      for(const float value:object.positions[v])out.push_back(std::bit_cast<std::uint32_t>(value));
      for(const float value:object.normals[v])out.push_back(std::bit_cast<std::uint32_t>(value));
    }
  };
  if(filled) {
    // The rigid mesh is its own reference: one identity palette entry.
    Particle3DVolumeMesh mesh;mesh.positions.reserve(vertices);mesh.parts.assign(vertices,0U);
    for(const auto& p:object.positions)mesh.positions.push_back({p[0],p[1],p[2]});
    mesh.triangles=std::move(object.triangles);mesh.groups=std::move(object.groups);
    auto words_filled=particle_3d_volume_words(mesh,volume,maximum_bytes-words*sizeof(std::uint32_t));
    if(!words_filled)return nullptr;
    VolumeTail filling{.words=std::move(*words_filled),.fill=volume.fill,.reference=particle_3d_rigid_object_pose()->words};
    const auto total=words+volume_words(filling);
    refuse(total);
    return rigid_colors(finish_volume(filling,1,vertices,0,1,0,digest,total,tail),object.colors,refuse);
  }
  return rigid_colors(finish(object.entries,emit,1,vertices,0,1,0,digest,words,tail),object.colors,refuse);
}

std::shared_ptr<const Particle3DShapeSource> particle_3d_rigid_object_pose() {
  static const auto pose=[] {
    auto result=std::make_shared<Particle3DShapeSource>();
    result->words={1U,0U,0U,0U};
    for(unsigned end=0;end<2;++end)for(unsigned i=0;i<kParticleObjectPaletteWords;++i)
      result->words.push_back(std::bit_cast<std::uint32_t>(i%5==0?1.f:0.f));
    result->digest=0x5249474944504f53ULL; // "RIGIDPOS"
    return std::shared_ptr<const Particle3DShapeSource>(std::move(result));
  }();
  return pose;
}
} // namespace vecto::core
