#include "particles_3d_object_branch.hpp"
#include "particles_3d_object_color.hpp"
#include "particles_3d_object_source.hpp"
#include "particles_3d_shape_source.hpp"
#include "solid/geometry/parametric_mesh.hpp"
#include "solid/geometry/solid_geometry.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/solid_family.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/swatch.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <list>
#include <mutex>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
using Vec=std::array<double,3>;
Vec sub(Vec a,Vec b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
Vec add(Vec a,Vec b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
Vec cross(Vec a,Vec b){return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};}
double dot(Vec a,Vec b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
double length(Vec a){return std::sqrt(dot(a,a));}
Vec of(const std::array<float,3>& p){return {p[0],p[1],p[2]};}
// The nearest ancestor (not `root` itself) with a Solid tag, which Solids below `root` inherit.
std::optional<Uuid> solid_ancestor(const Document& document,const Uuid& root) {
  std::size_t depth{};
  for(auto at=document.parent_of(root);at && depth<4096;at=document.parent_of(*at),++depth)
    if(document.solids.solid(*at))return at;
  return std::nullopt;
}
using Piece=Particle3DSolidPiece;
// Built meshes, retained across frame builds by the digest of their pieces.
struct Store final { std::mutex mutex; std::list<std::shared_ptr<const Particle3DShapeSource>> tables; };
Store& store() { static Store value; return value; }
constexpr std::size_t kRetainedTables=4;
constexpr double kSharpEdge=kParticle3DSharpEdgeDegrees*std::numbers::pi/180;

std::shared_ptr<const Particle3DShapeSource> mesh_table(const std::vector<Piece>& pieces,Particle3DObjectEmit emit,
    const Particle3DObjectVolume& volume,bool inherit_color,std::uint64_t digest,std::size_t maximum_bytes) {
  Particle3DRigidObject object;
  const auto words=[&]{return (object.positions.size()*kParticleObjectVertexWords+object.entries.size()*kParticleObjectEntryWords)*sizeof(std::uint32_t);};
  std::vector<Vec> normals;
  for(std::uint32_t index=0;index<pieces.size();++index) {
    const auto& piece=pieces[index];const auto& m=piece.local.m;
    const double scale=std::max(std::hypot(m[0],m[4],m[8]),std::hypot(m[1],m[5],m[9]));
    if(!(scale>0) || !std::isfinite(scale))continue;
    solid::Mesh mesh;
    try {mesh=particle_3d_solid_piece_mesh(piece,.25/scale);} catch(const std::runtime_error&) {continue;}
    if(mesh.vertices.size()>=UINT32_MAX-object.positions.size())throw std::runtime_error("3D particle Object Solid mesh is too large.");
    const auto base=std::uint32_t(object.positions.size());
    for(const auto& v:mesh.vertices) {
      const auto q=piece.local.map({v.x,v.y,v.z});
      object.positions.push_back({float(q.x),float(q.y),float(q.z)});
    }
    // Inherit Color: the Solid's material colour, as the Solid renders it.
    if(inherit_color)object.colors.resize(object.positions.size(),particle_3d_solid_piece_color(piece));
    normals.resize(object.positions.size(),Vec{});
    const auto at=[&](std::uint32_t i){return of(object.positions[base+i]);};
    // Outward faces: a closed mesh whose signed volume is negative is wound inward here.
    double signed_volume{};
    for(const auto& t:mesh.triangles)signed_volume+=dot(at(t.a),cross(at(t.b),at(t.c)));
    std::vector<std::array<std::uint32_t,3>> triangles;triangles.reserve(mesh.triangles.size());
    for(const auto& t:mesh.triangles) {
      if(t.a>=mesh.vertices.size() || t.b>=mesh.vertices.size() || t.c>=mesh.vertices.size())
        throw std::runtime_error("3D particle Object Solid mesh is malformed.");
      triangles.push_back(signed_volume<0?std::array{t.a,t.c,t.b}:std::array{t.a,t.b,t.c});
    }
    std::vector<Vec> faces(triangles.size());
    for(std::size_t f=0;f<triangles.size();++f) {
      const auto& t=triangles[f];const auto a=at(t[0]),b=at(t[1]),c=at(t[2]);
      faces[f]=cross(sub(b,a),sub(c,a));
      for(const auto i:t)normals[base+i]=add(normals[base+i],faces[f]);
    }
    if(emit==Particle3DObjectEmit::volume)
      // Each piece's mesh closes its own surface.
      for(const auto& t:triangles){object.triangles.push_back({base+t[0],base+t[1],base+t[2]});object.groups.push_back(index);}
    else if(emit==Particle3DObjectEmit::vertices)
      for(std::uint32_t v=0;v<mesh.vertices.size();++v)object.entries.push_back({0,{base+v,0,0},1.,at(v)});
    else if(emit==Particle3DObjectEmit::surface)
      for(std::size_t f=0;f<triangles.size();++f) {
        const auto& t=triangles[f];const double area=.5*length(faces[f]);
        if(!(area>0) || !std::isfinite(area))continue;
        const auto a=at(t[0]),b=at(t[1]),c=at(t[2]);
        object.entries.push_back({0,{base+t[0],base+t[1],base+t[2]},area,{(a[0]+b[0]+c[0])/3,(a[1]+b[1]+c[1])/3,(a[2]+b[2]+c[2])/3}});
      }
    else {
      // Sharp edges: the faces on each edge, kept when not exactly two or when they bend.
      struct Edge final { std::uint32_t faces{}; std::size_t first{}, second{}; };
      std::unordered_map<std::uint64_t,Edge> edges;edges.reserve(3*triangles.size());
      std::vector<std::uint64_t> order;
      for(std::size_t f=0;f<triangles.size();++f)for(unsigned e=0;e<3;++e) {
        const auto i=triangles[f][e],j=triangles[f][(e+1)%3];if(i==j)continue;
        const auto key=std::uint64_t(std::min(i,j))<<32|std::max(i,j);
        auto [edge,inserted]=edges.try_emplace(key);
        if(inserted){order.push_back(key);edge->second.first=f;} else if(edge->second.faces==1)edge->second.second=f;
        ++edge->second.faces;
      }
      for(const auto key:order) {
        const auto& edge=edges.at(key);
        if(edge.faces==2) {
          const auto& a=faces[edge.first];const auto& b=faces[edge.second];const double size=length(a)*length(b);
          if(size>0 && dot(a,b)>=std::cos(kSharpEdge)*size)continue;
        }
        const auto i=std::uint32_t(key>>32),j=std::uint32_t(key);
        const auto a=at(i),b=at(j);const double size=length(sub(b,a));
        if(size>0 && std::isfinite(size))object.entries.push_back({0,{base+i,base+j,0},size,{(a[0]+b[0])/2,(a[1]+b[1])/2,(a[2]+b[2])/2}});
      }
    }
    if(words()>maximum_bytes)
      throw std::runtime_error("3D particle Object emission needs more than "+std::to_string(maximum_bytes)+
          " bytes of Solid birth table (the simulation input limit). Simplify the Solid outlines.");
  }
  if(object.entries.empty() && object.triangles.empty())return nullptr;
  object.normals.reserve(normals.size());
  for(const auto& n:normals) {
    const double size=length(n);
    object.normals.push_back(size>0?std::array{float(n[0]/size),float(n[1]/size),float(n[2]/size)}:std::array{0.f,0.f,-1.f});
  }
  return particle_3d_rigid_object_table(std::move(object),emit,volume,digest,maximum_bytes);
}
} // namespace

std::array<float,4> particle_3d_solid_piece_color(const Particle3DSolidPiece& piece) {
  // Material colours are linear already (glTF base colour factors).
  if(piece.parametric)return piece.surface?piece.surface->surface.base_color:fallback_surface_material(false).base_color;
  return particle_3d_linear_color(piece.solid->material.base_color);
}

solid::Mesh particle_3d_solid_piece_mesh(const Particle3DSolidPiece& piece,double tolerance) {
  // The Solid renderer draws a parametric 3D primitive's own mesh in place of its footprint.
  if(piece.parametric)return solid::make_parametric_mesh(*piece.parametric);
  return solid::make_solid_mesh(*piece.path,*piece.solid,tolerance);
}

bool particle_3d_solid_branch(const Document& document,const Uuid& root) {
  if(document.solids.solids().empty())return false;
  if(document.solids.solid(root) || solid_ancestor(document,root))return true;
  return std::ranges::any_of(document.solids.solids(),[&](const SolidIntent& solid) {
    std::size_t depth{};
    for(auto at=document.parent_of(solid.owner);at && depth<4096;at=document.parent_of(*at),++depth)if(*at==root)return true;
    return false;
  });
}

std::optional<std::vector<Particle3DSolidPiece>> particle_3d_solid_pieces(const Document& document,const Uuid& root,
    double frame,Particle3DShapeCapture* capture,const Document* authored) {
  const auto items=particle_3d_capture_branch(document,root,{capture,authored,frame});
  const auto root_world=spatial_world(document,root);
  const auto root_inverse=root_world?inverse(*root_world):std::nullopt;
  if(!root_inverse)return std::nullopt;
  std::vector<Particle3DSolidPiece> pieces;SolidSourceCache cache;
  std::unordered_map<Uuid,std::optional<SpatialMatrix>> placements;
  for(const auto& item:items) {
    const auto* solid=item_solid(document,item);if(!solid)continue;
    const auto fill=evaluated_solid_fill(item,cache);if(!fill)continue;
    auto [placement,inserted]=placements.try_emplace(item.owner);
    if(inserted)placement->second=flat_to_spatial(document,item.owner);
    if(!placement->second)continue;
    pieces.push_back({fill->path,solid,compose(*root_inverse,compose(*placement->second,spatial_matrix(item.world_matrix))),
        item.parametric_3d,item.surface_material});
  }
  return pieces;
}

void hash_particle_3d_solid_piece(ContentHasher& hash,const Particle3DSolidPiece& piece,bool inherit_color) {
  const auto& path=*piece.path;const auto& solid=*piece.solid;
  hash << path.fill_rule << path.elements.size();
  for(const auto& element:path.elements){hash << element.verb;for(const auto& p:element.points)hash << p.x << p.y;}
  hash << std::uint32_t(solid.mode) << std::uint32_t(solid.direction) << solid.depth << solid.bevel_radius <<
      std::uint32_t(solid.smoothing) << solid.angle_limit << solid.smoothing_angle << solid.inflate_amount;
  hash << bool(piece.parametric);
  if(piece.parametric) {
    hash << piece.parametric->kind << piece.parametric->edges << piece.parametric->variant;
    for(const auto& number:parametric_3d_numbers())hash << (*piece.parametric).*number.member;
  }
  if(inherit_color)for(const float value:particle_3d_solid_piece_color(piece))hash << value;
  for(const double value:piece.local.m)hash << value;
}

std::optional<Uuid> particle_3d_solid_ancestor(const Document& document,const Uuid& root) {return solid_ancestor(document,root);}

std::shared_ptr<const Particle3DShapeSource> particle_3d_solid_source(const Document& document,const Uuid& root,
    Particle3DObjectEmit emit,const Particle3DObjectVolume& requested,bool inherit_color,double frame,
    const std::shared_ptr<const Particle3DShapeSource>& previous,std::size_t maximum_bytes,Particle3DShapeCapture* capture,
    const Document* authored) {
  const auto volume=emit==Particle3DObjectEmit::volume?requested:Particle3DObjectVolume{};
  const auto pieces=particle_3d_solid_pieces(document,root,frame,capture,authored);
  if(!pieces)return nullptr;
  ContentHasher hash;hash << std::string_view("solid_source") << std::uint32_t(emit) << std::uint32_t(volume.fill) << volume.spacing <<
      inherit_color << pieces->size();
  for(const auto& piece:*pieces)hash_particle_3d_solid_piece(hash,piece,inherit_color);
  const auto digest=hash.finish().low;
  if(previous && previous->digest==digest)return previous;
  {
    auto& retained=store();std::lock_guard lock(retained.mutex);
    for(auto it=retained.tables.begin();it!=retained.tables.end();++it)if((*it)->digest==digest) {
      retained.tables.splice(retained.tables.begin(),retained.tables,it);
      if(retained.tables.front()->words.size()*sizeof(std::uint32_t)>maximum_bytes)
        throw std::runtime_error("3D particle Object emission needs more birth table than the simulation input limit leaves.");
      return retained.tables.front();
    }
  }
  auto table=mesh_table(*pieces,emit,volume,inherit_color,digest,maximum_bytes);
  if(table) {
    auto& retained=store();std::lock_guard lock(retained.mutex);
    retained.tables.push_front(table);
    if(retained.tables.size()>kRetainedTables)retained.tables.pop_back();
  }
  return table;
}

std::shared_ptr<const Particle3DShapeSource> Particle3DObjectBranch::build(const Document& document,const Uuid& root,
    Particle3DObjectEmit emit,const Particle3DObjectVolume& volume,bool inherit_color,double frame,std::size_t maximum_bytes,
    Particle3DShapeCapture* capture,const Document& authored) const {
  if(solid_)return particle_3d_solid_source(document,root,emit,volume,inherit_color,frame,last,maximum_bytes,capture,&authored);
  // A flat branch has no inside: Volume fills its area as Surface does.
  if(emit==Particle3DObjectEmit::vertices)return nullptr;
  return particle_3d_object_shape_source(document,root,emit==Particle3DObjectEmit::edges?Particle3DEmitFrom::stroke:Particle3DEmitFrom::fill,
      last,maximum_bytes,{capture,&authored,frame},inherit_color);
}

std::shared_ptr<const Particle3DShapeSource> Particle3DObjectBranch::source(const Document& document,const Uuid& root,
    Particle3DObjectEmit emit,const Particle3DObjectVolume& requested,bool inherit_color,double seconds,double fps,
    std::size_t maximum_bytes,std::unique_ptr<Particle3DShapeCapture>& capture) {
  // Splats use the Gaussian Splat capture path; a 2D or Solid branch births nothing.
  if (emit == Particle3DObjectEmit::splats) {
    return nullptr;
  }
  const auto volume=emit==Particle3DObjectEmit::volume?requested:Particle3DObjectVolume{};
  if(!scanned_) {
    // Particles inside the source would evaluate inside this simulation (its own system too).
    for(std::vector<Uuid> pending{root};!pending.empty();) {
      const auto id=pending.back();pending.pop_back();
      if(const auto* group=document.find_group(id);group && group->particles_3d)
        throw std::runtime_error("A 3D particle Object source cannot hold 3D particles; pick another Source.");
      if(const auto* children=document.children_of(id))pending.insert(pending.end(),children->begin(),children->end());
    }
    scanned_=true;solid_=particle_3d_solid_branch(document,root);
    owners_=particle_3d_object_branch_owners(document,root);
    // An inherited Solid tag shapes the meshes too (its depth, bevel…).
    if(solid_)if(const auto ancestor=solid_ancestor(document,root);ancestor && !document.solids.solid(root))owners_.push_back(*ancestor);
    // Deformer parents shape a 2D source as drawn: their keys and clocks drive it too.
    const auto deformers=solid_?std::vector<Uuid>{}:particle_3d_object_deformers(document,root);
    for(const auto& id:deformers)if(std::ranges::find(owners_,id)==owners_.end())owners_.push_back(id);
    evaluated_=solid_ || !deformers.empty() || particle_3d_object_branch_evaluated(document,root);
    const std::unordered_set<Uuid> read(owners_.begin(),owners_.end());
    animated_=std::ranges::any_of(document.composed_read_animation_tracks(),[&](const AnimationTrack& track){return track.enabled && read.contains(track.owner);}) ||
        (evaluated_ && particle_3d_shape_time_driven(document,owners_));
    // The swatches the source's colour fields link to (a gradient swatch's stops may link on).
    std::unordered_set<Uuid> linked;
    const auto& swatches=document.swatches.swatches();
    for(bool grew=!swatches.links.empty() || !swatches.gradient_links.empty();grew;) {
      grew=false;
      const auto follow=[&](const auto& links) {
        for(const auto& link:links)
          if((read.contains(link.target.owner) || linked.contains(link.target.owner)) && linked.insert(link.swatch).second)grew=true;
      };
      follow(swatches.links);
      follow(swatches.gradient_links);
    }
    swatch_animated_=!linked.empty() &&
        std::ranges::any_of(document.composed_read_animation_tracks(),[&](const AnimationTrack& track){return track.enabled && linked.contains(track.owner);});
  }
  if(evaluated_ && !capture)capture=std::make_unique<Particle3DShapeCapture>();
  const double frame=seconds*fps;
  if(animated_ || (inherit_color && swatch_animated_)) {
    const auto sampled=sampled_owners_at_frame(document,frame,owners_);
    return build(*sampled,root,emit,volume,inherit_color,frame,maximum_bytes,capture.get(),document);
  }
  const auto slot=2*std::size_t(emit)+(inherit_color?1U:0U);
  if(!built_[slot] || still_volume_[slot]!=volume) {
    // Equal history inputs mean an equal static evaluation: keep the retained table.
    // Object 2D tables mark header word 5 (particle_3d_object_shape_source).
    const auto* words=last?&last->words:nullptr;
    // A Solid Volume table also carries its fill (header word 13); a Grid's spacing is not
    // recorded, so a retained Grid is rebuilt (the store returns it while unchanged).
    const bool same_fill=emit!=Particle3DObjectEmit::volume || (words && words->size()>13 && (*words)[13]==std::uint32_t(volume.fill) &&
        volume.fill!=Particle3DObjectFill::grid);
    // Colours are present exactly with Inherit Color (kind 3: part word 7, Shape: header word 6).
    const bool retained=evaluated_ && words && words->size()>6 && (solid_?(*words)[1]==3U && (*words)[2]==std::uint32_t(emit) && same_fill &&
        (*words)[3]+7<words->size() && ((*words)[(*words)[3]+7]!=0U)==inherit_color:
        emit!=Particle3DObjectEmit::vertices && (*words)[5]==1U && (*words)[1]==(emit==Particle3DObjectEmit::edges?1U:0U) &&
        ((*words)[6]!=0U)==inherit_color);
    if(retained) {
      still_[slot]=last;
    } else if(inherit_color && has_unresolved_swatch_links(document)) {
      // Static intent still holds the base colors under Global swatch links; births
      // inherit the linked colors the source displays at this sample.
      const auto linked=sampled_owners_at_frame(document,frame,owners_);
      still_[slot]=build(*linked,root,emit,volume,inherit_color,frame,maximum_bytes,capture.get(),document);
    } else {
      still_[slot]=build(document,root,emit,volume,inherit_color,frame,maximum_bytes,capture.get(),document);
    }
    built_[slot]=true;still_volume_[slot]=volume;
  }
  return still_[slot];
}
} // namespace vecto::core
