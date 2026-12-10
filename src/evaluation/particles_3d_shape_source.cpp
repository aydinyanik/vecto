#include "particles_3d_shape_source.hpp"
#include "particles_3d_object_color.hpp"
#include "animation_time_dependencies.hpp"
#include "dependency_index.hpp"
#include "vecto/core/action_result.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/spline_3d.hpp"
#include "solid/geometry/parametric_mesh.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <numbers>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {
struct Contour final { std::vector<Point> points; bool closed{}; };
// A 3D Spline off its plane (docs/features/splines-3d.md section 8): its contours sampled in
// local 3D and its anchor points.
struct Curve3 final {
  std::vector<Spline3DPolyline> lines;
  std::vector<SpatialPoint> anchors;
};
// One nested shape: its own outline, its fill rule and its matrix below the emitter; with Inherit
// Color (Object 2D sources) the paint its births take. A parametric 3D primitive also carries the
// mesh the Solid renderer draws in place of its outline (its footprint rectangle), in the
// outline's frame: it is read instead of the outline.
// A 3D Spline off its plane also carries `curve`: the curve readers (Stroke births, Follow Path,
// Path Field, Form vertices) take it instead of the outline, which stays the flattened curve.
// It has no inside, so Fill and Polygon Centers read nothing from it.
struct Piece final {
  CanonicalPath path;
  SpatialMatrix local;
  Particle3DPaint paint{};
  std::shared_ptr<const solid::Mesh> mesh{};
  std::shared_ptr<const Curve3> curve{};
};
struct Vector3 final { double x{},y{},z{}; };
Vector3 operator-(Vector3 a,Vector3 b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
Vector3 cross(Vector3 a,Vector3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
double dot(Vector3 a,Vector3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
double length(Vector3 a){return std::sqrt(dot(a,a));}
// Emitter-local points as the GPU table stores them (float), so weights and degeneracy
// tests describe exactly what the GPU samples.
Vector3 at(const SpatialMatrix& m,Point p){const auto q=m.map({p.x,p.y,0});return {double(float(q.x)),double(float(q.y)),double(float(q.z))};}
Vector3 at(const SpatialMatrix& m,const SpatialPoint& p) {
  const auto q=m.map(p);
  return {double(float(q.x)),double(float(q.y)),double(float(q.z))};
}
Vector3 along(const SpatialMatrix& m,double x,double y){return {m.m[0]*x+m.m[1]*y,m.m[4]*x+m.m[5]*y,m.m[8]*x+m.m[9]*y};}

// Branches read as authored outlines: primitives without Field targets, paths and
// groups without layout or other procedural roles, none with modifier children.
bool plain_group(const GroupIntent& g) {
  return !g.layout && g.layout_fields.empty() && !g.perspective && !g.pattern && !g.live_paint && !g.composition &&
      !g.alembic && !g.alembic_proxy && !g.drawing_sheet && !g.filter_layer && !g.dimension && !g.editorial && !g.recording;
}
bool leaf(const Document& document,const Uuid& id) {const auto* children=document.children_of(id);return !children || children->empty();}
// A Node Graph on the object can replace its geometry (Geometry Output), which only the
// evaluated capture draws. Nested particle objects are never read as geometry.
bool graphed(const Document& document,const Uuid& id) {
  const auto* object=document.object_of(id);
  const auto* group=document.find_group(id);
  return object && !object->node_graphs.empty() && !(group && group->particles_3d);
}
bool graphed_branch(const Document& document,const Uuid& root) {
  if(!document.has_node_graphs())return false;
  for(std::vector<Uuid> pending{root};!pending.empty();) {
    const auto id=pending.back();
    pending.pop_back();
    if(graphed(document,id))return true;
    if(const auto* children=document.children_of(id))pending.insert(pending.end(),children->begin(),children->end());
  }
  return false;
}
// Simulations advance from their own history; a frame capture cannot replay them.
bool simulated(const Document& document,const Uuid& root) {
  for(std::vector<Uuid> pending{root};!pending.empty();) {
    const auto id=pending.back();pending.pop_back();
    if(document.physics.rigid_body(id) || document.physics.rope(id) || document.physics.fluid(id))return true;
    if(const auto* generate=document.find_generate_modifier(id);generate && (generate->kind==GenerateModifierKind::particle_system ||
        generate->kind==GenerateModifierKind::trail || generate->kind==GenerateModifierKind::automata))return true;
    if(const auto* children=document.children_of(id))pending.insert(pending.end(),children->begin(),children->end());
  }
  return false;
}
// The emitter-local matrix of `node`, a descendant of `root` whose local is `root_local`.
std::optional<SpatialMatrix> below(const Document& document,const Uuid& root,const SpatialMatrix& root_local,const Uuid& node) {
  std::vector<const TransformIntent*> chain;
  for(std::optional<Uuid> at=node;at!=root;at=document.parent_of(*at)) {
    if(!at || chain.size()>4096)return std::nullopt;
    if(const auto* transform=document.transform_of(*at))chain.push_back(transform);
  }
  auto local=root_local;
  for(auto it=chain.rbegin();it!=chain.rend();++it)local=compose(local,spatial_matrix(**it));
  return local;
}
struct Collector final {
  const Document& document;
  const Particle3DShapeContext& context;
  bool colors{}; // Inherit Color: every piece is captured, so its evaluated paint is known.
  Particle3DEmitFrom from{};
  std::unique_ptr<Particle3DShapeCapture> owned{};
  std::vector<Piece> pieces{};
  // Evaluated geometry of `id`, each item placed in the plane of its source object
  // (clones and generated members: in the captured root's plane). With `through` the
  // deformer ancestor `through` is captured instead and only the items of `id`'s subtree kept,
  // so `id` births as it is drawn, deformed.
  void capture(const Uuid& id,const SpatialMatrix& local,const Uuid* through=nullptr) {
    if(!context.capture){owned=std::make_unique<Particle3DShapeCapture>();}
    Particle3DShapeContext own=context;if(owned)own.capture=owned.get();
    const auto items=std::make_shared<const std::vector<DrawItem>>(particle_3d_capture_branch(document,through?*through:id,own));
    const auto root_world=document.world_matrix(id);
    for(std::size_t index=0;index<items->size();++index) {
      const auto& item=(*items)[index];
      if(!item.path || !root_world)continue;
      auto plane=id;bool nested{};
      if(!item.source.empty() && item.source!=id)
        for(std::optional<Uuid> at=document.parent_of(item.source);at;at=document.parent_of(*at))if(*at==id){nested=true;break;}
      if(through && item.source!=id && !nested)continue;
      if(nested && item.clone_occurrences.empty())plane=item.source;
      const auto plane_world=plane==id?root_world:document.world_matrix(plane);
      const auto plane_inverse=plane_world?inverse(*plane_world):std::nullopt;
      const auto plane_local=below(document,id,local,plane);
      if(!plane_inverse || !plane_local)continue;
      pieces.push_back({*item.path,compose(*plane_local,spatial_matrix(compose(*plane_inverse,item.world_matrix))),
          colors?particle_3d_item_paint(items,index,from==Particle3DEmitFrom::stroke):Particle3DPaint{}});
      // The welded shape: seam copies would double vertices and read as open edges.
      if(item.parametric_3d)pieces.back().mesh=std::make_shared<const solid::Mesh>(solid::make_parametric_mesh(*item.parametric_3d,false));
    }
  }
  // A 3D Spline draws nothing, so it is read directly: while flat as its curve, like a path,
  // and off its plane point by point as well.
  void add_spline(const Spline3DIntent& spline,const SpatialMatrix& local) {
    Piece piece{evaluate_live_path_corners(spline),local};
    const double scale=std::max(length(along(local,1,0)),length(along(local,0,1)));
    if(!spline_3d_flat(spline) && scale>0 && std::isfinite(scale)) {
      auto curve=std::make_shared<Curve3>();
      curve->lines=spline_3d_polylines_within(spline,.25/scale);
      for(const auto& contour:spline.contours)
        for(const auto& anchor:contour.anchors)
          curve->anchors.push_back(spline_3d_anchor_points(spline,anchor).position);
      piece.curve=std::move(curve);
    }
    pieces.push_back(std::move(piece));
  }
  // `own` false places `id` itself at `parent` (an Object source in its own frame).
  void collect(const Uuid& id,const SpatialMatrix& parent,std::size_t depth,bool own=true) {
    if(depth>4096 || !document.enabled_of(id).value_or(true) || document.masks.find(id))return;
    const auto* transform=own?document.transform_of(id):nullptr;
    const auto local=transform?compose(parent,spatial_matrix(*transform)):parent;
    if(const auto* spline=document.splines_3d.find(id)) {
      add_spline(*spline,local);
      return;
    }
    // A parametric 3D primitive is captured for its mesh parameters.
    const auto* primitive=document.find_primitive(id);
    if((colors && (primitive || document.find_path(id))) || (primitive && primitive->kind==PrimitiveKind::parametric_3d) ||
        graphed(document,id)) {
      capture(id,local);
      return;
    }
    if(primitive && primitive->field_assignments.empty() && leaf(document,id))
      pieces.push_back({make_primitive_path(artboard_sized_primitive(document,*primitive)),local});
    else if(const auto* path=document.find_path(id);path && leaf(document,id))pieces.push_back({evaluate_live_path_corners(*path),local});
    else if(const auto* group=document.find_group(id);group && group->particles_3d)return;
    else if(group && plain_group(*group)) {for(const auto& child:group->children)collect(child,local,depth+1);}
    else capture(id,local);
  }
};
void hash_pieces(ContentHasher& hash,const std::vector<Piece>& pieces) {
  hash << pieces.size();
  for(const auto& piece:pieces) {
    hash << piece.path.fill_rule << piece.path.elements.size();
    for(const auto& element:piece.path.elements){hash << element.verb;for(const auto& p:element.points)hash << p.x << p.y;}
    for(const double value:piece.local.m)hash << value;
    hash << bool(piece.curve);
    if(piece.curve) {
      // Local Z is not part of the outline.
      for(const auto& line:piece.curve->lines) {
        hash << line.closed << line.points.size();
        for(const auto& point:line.points)hash << point.x << point.y << point.z;
      }
      for(const auto& anchor:piece.curve->anchors)hash << anchor.x << anchor.y << anchor.z;
    }
    hash << bool(piece.mesh);
    if(!piece.mesh)continue;
    hash << piece.mesh->vertices.size() << piece.mesh->triangles.size();
    for(const auto& v:piece.mesh->vertices)hash << v.x << v.y << v.z;
    for(const auto& t:piece.mesh->triangles)hash << t.a << t.b << t.c;
  }
}
// A piece's mesh in the emitter's frame, wound outward (a closed mesh whose signed volume is
// negative there is turned), with each face's area-weighted normal and each vertex's normal.
struct MappedMesh final {
  std::vector<Vector3> points;
  std::vector<std::array<std::uint32_t,3>> triangles;
  std::vector<Vector3> faces,normals;
};
MappedMesh mapped_mesh(const Piece& piece) {
  MappedMesh out;
  const auto& mesh=*piece.mesh;
  for(const auto& v:mesh.vertices) {
    const auto q=piece.local.map({v.x,v.y,v.z});
    out.points.push_back({double(float(q.x)),double(float(q.y)),double(float(q.z))});
  }
  double volume{};
  for(const auto& t:mesh.triangles) {
    if(t.a>=out.points.size() || t.b>=out.points.size() || t.c>=out.points.size())
      throw std::runtime_error("3D particle Shape source: a parametric 3D primitive's mesh is malformed.");
    volume+=dot(out.points[t.a],cross(out.points[t.b],out.points[t.c]));
  }
  out.normals.resize(out.points.size());
  for(const auto& t:mesh.triangles) {
    const auto& triangle=out.triangles.emplace_back(volume<0?std::array{t.a,t.c,t.b}:std::array{t.a,t.b,t.c});
    const auto& a=out.points[triangle[0]];
    const auto face=cross(out.points[triangle[1]]-a,out.points[triangle[2]]-a);
    out.faces.push_back(face);
    for(const auto i:triangle)out.normals[i]={out.normals[i].x+face.x,out.normals[i].y+face.y,out.normals[i].z+face.z};
  }
  return out;
}
Vector3 unit(Vector3 v) {
  const double size=length(v);
  return size>0 && std::isfinite(size)?Vector3{v.x/size,v.y/size,v.z/size}:Vector3{};
}
bool evaluated_branch(const Document& document,const Uuid& id,std::size_t depth) {
  if(depth>4096 || !document.enabled_of(id).value_or(true) || document.masks.find(id))return false;
  if(graphed(document,id))return true;
  if(const auto* primitive=document.find_primitive(id))return !primitive->field_assignments.empty() || !leaf(document,id);
  if(document.find_path(id))return !leaf(document,id);
  if(document.splines_3d.find(id))return false;
  const auto* group=document.find_group(id);
  if(!group)return true;
  if(group->particles_3d)return false;
  if(!plain_group(*group))return true;
  return std::ranges::any_of(group->children,[&](const Uuid& child){return evaluated_branch(document,child,depth+1);});
}
// Uniform steps whose chords stay within `tolerance` of each curve (h^2/8 max|B''|).
std::vector<Contour> flatten(const CanonicalPath& path,double tolerance) {
  std::vector<Contour> contours;Point current{},start{};
  const auto open=[&]()->Contour& {
    if(contours.empty() || contours.back().closed)contours.push_back({{current},false});
    return contours.back();
  };
  const auto steps=[&](double second_difference,double factor) {
    return int(std::clamp(std::ceil(std::sqrt(factor*second_difference/tolerance)),1.,1024.));
  };
  const auto bend=[](Point a,Point b,Point c){return std::hypot(a.x-2*b.x+c.x,a.y-2*b.y+c.y);};
  for(const auto& element:path.elements) {
    const auto& p=element.points;
    switch(element.verb) {
      case PathVerb::move:contours.push_back({{p[0]},false});current=start=p[0];break;
      case PathVerb::line:open().points.push_back(p[0]);current=p[0];break;
      case PathVerb::quadratic: {
        auto& contour=open();const int n=steps(bend(current,p[0],p[1]),.25);
        for(int i=1;i<=n;++i) {
          const double t=double(i)/n,u=1-t;
          contour.points.push_back({u*u*current.x+2*u*t*p[0].x+t*t*p[1].x,u*u*current.y+2*u*t*p[0].y+t*t*p[1].y});
        }
        current=p[1];break;
      }
      case PathVerb::cubic: {
        auto& contour=open();const int n=steps(std::max(bend(current,p[0],p[1]),bend(p[0],p[1],p[2])),.75);
        for(int i=1;i<=n;++i) {
          const double t=double(i)/n,u=1-t,a=u*u*u,b=3*u*u*t,c=3*u*t*t,d=t*t*t;
          contour.points.push_back({a*current.x+b*p[0].x+c*p[1].x+d*p[2].x,a*current.y+b*p[0].y+c*p[1].y+d*p[2].y});
        }
        current=p[2];break;
      }
      case PathVerb::close:if(!contours.empty())contours.back().closed=true;current=start;break;
    }
  }
  for(auto& contour:contours)
    if(contour.points.size()>1 && contour.points.back()==contour.points.front()){contour.points.pop_back();contour.closed=true;}
  std::erase_if(contours,[](const Contour& c){return c.points.size()<2;});
  return contours;
}
// Exact filled region of `contours` under `rule` as triangles: y-slabs at every vertex
// and crossing, spans between edges ordered inside each slab, and a span continued while
// the same two edges bound it. Handles holes, overlaps and self-intersections.
void fill_triangles(const std::vector<Contour>& contours,FillRule rule,std::vector<std::array<Point,3>>& out) {
  struct Edge final { Point top,bottom;int winding; };
  std::vector<Edge> edges;std::vector<double> ys;
  for(const auto& contour:contours)for(std::size_t i=0;i<contour.points.size();++i) {
    const auto a=contour.points[i],b=contour.points[(i+1)%contour.points.size()];
    ys.push_back(a.y);
    if(a.y!=b.y)edges.push_back(a.y<b.y?Edge{a,b,1}:Edge{b,a,-1});
  }
  if(edges.size()>(1U<<20))throw std::runtime_error("3D particle Shape emission supports at most 1048576 outline segments per shape. Simplify the shape.");
  std::ranges::sort(edges,{},[](const Edge& e){return e.top.y;});
  for(std::size_t i=0;i<edges.size();++i)for(std::size_t j=i+1;j<edges.size() && edges[j].top.y<edges[i].bottom.y;++j) {
    const auto& a=edges[i];const auto& b=edges[j];
    if(std::max(a.top.x,a.bottom.x)<std::min(b.top.x,b.bottom.x) || std::max(b.top.x,b.bottom.x)<std::min(a.top.x,a.bottom.x))continue;
    const Point r{a.bottom.x-a.top.x,a.bottom.y-a.top.y},s{b.bottom.x-b.top.x,b.bottom.y-b.top.y};
    const double denominator=r.x*s.y-r.y*s.x;if(denominator==0)continue;
    const Point q{b.top.x-a.top.x,b.top.y-a.top.y};
    const double t=(q.x*s.y-q.y*s.x)/denominator,u=(q.x*r.y-q.y*r.x)/denominator;
    if(t>0 && t<1 && u>0 && u<1)ys.push_back(a.top.y+t*r.y);
  }
  // Cuts within rounding of each other (a crossing on a vertex's row) merge into the
  // lowest, so no sliver slab is left; edge ends within `snap` of a cut belong to it.
  std::ranges::sort(ys);
  const double snap=1e-9*(ys.empty()?1:std::max({1.,std::abs(ys.front()),std::abs(ys.back())}));
  ys.erase(std::unique(ys.begin(),ys.end(),[&](double a,double b){return b-a<=snap;}),ys.end());
  const auto x_at=[](const Edge& e,double y){return e.top.x+(y-e.top.y)*(e.bottom.x-e.top.x)/(e.bottom.y-e.top.y);};
  const auto filled=[&](int winding){return rule==FillRule::even_odd?(winding&1)!=0:winding!=0;};
  struct Span final { std::size_t left,right;double y; };
  std::vector<Span> open,next;std::vector<std::size_t> active;std::vector<std::pair<double,std::size_t>> order;
  const auto emit=[&](const Span& span,double y) {
    const auto& l=edges[span.left];const auto& r=edges[span.right];
    const Point p0{x_at(l,span.y),span.y},p1{x_at(r,span.y),span.y},p2{x_at(r,y),y},p3{x_at(l,y),y};
    if(p1.x>p0.x)out.push_back({p0,p1,p2});
    if(p2.x>p3.x)out.push_back({p0,p2,p3});
  };
  std::size_t added{};
  for(std::size_t slab=0;slab+1<ys.size();++slab) {
    const double y0=ys[slab],y1=ys[slab+1];
    std::erase_if(active,[&](std::size_t e){return edges[e].bottom.y<=y0+snap;});
    while(added<edges.size() && edges[added].top.y<=y0+snap){if(edges[added].bottom.y>y0+snap)active.push_back(added);++added;}
    const double middle=.5*(y0+y1);order.clear();
    for(const auto e:active)order.push_back({x_at(edges[e],middle),e});
    std::ranges::sort(order);
    next.clear();int winding{};std::size_t left{};
    for(const auto& [x,e]:order) {
      const bool before=filled(winding);winding+=edges[e].winding;const bool after=filled(winding);
      if(!before && after)left=e;
      if(before && !after) {
        const auto found=std::ranges::find_if(open,[&](const Span& s){return s.left==left && s.right==e;});
        next.push_back({left,e,found==open.end()?y0:found->y});
      }
    }
    for(const auto& span:open)
      if(std::ranges::none_of(next,[&](const Span& s){return s.left==span.left && s.right==span.right;}))emit(span,y0);
    std::swap(open,next);
  }
  if(!ys.empty())for(const auto& span:open)emit(span,ys.back());
}
} // namespace

Particle3DShapeCapture::Particle3DShapeCapture():evaluator_(std::make_unique<RectangleEvaluator>()) {
  evaluator_->set_quality(EvaluationQuality::final);evaluator_->set_text_cache_budget(0);
}
Particle3DShapeCapture::~Particle3DShapeCapture()=default;
RectangleEvaluator& Particle3DShapeCapture::evaluator(){return *evaluator_;}

namespace {
// `root`'s subtree (with `root` itself when `own`), then what evaluated branches reference.
std::vector<Uuid> branch_owners(const Document& document,const Uuid& emitter,bool own) {
  std::vector<Uuid> owners;std::unordered_set<Uuid> seen{emitter};
  if(own)owners.push_back(emitter);
  const auto subtree=[&](const Uuid& root) {
    for(std::vector<Uuid> pending{root};!pending.empty() && owners.size()<(1U<<20);) {
      const auto id=pending.back();pending.pop_back();
      if(const auto* group=document.find_group(id);group && group->particles_3d && id!=emitter)continue;
      if(id!=emitter) {if(!seen.insert(id).second)continue;owners.push_back(id);}
      if(const auto* children=document.children_of(id))
        for(auto child=children->rbegin();child!=children->rend();++child)pending.push_back(*child);
    }
  };
  subtree(emitter);
  // References of evaluated branches: the referenced node, what it consumes and its ancestry.
  for(std::size_t i=0;i<owners.size() && owners.size()<(1U<<20);++i)
    for(const auto& target:node_dependencies(document,owners[i])) {
      if(seen.contains(target))continue;
      subtree(target);
      for(auto parent=document.parent_of(target);parent && seen.insert(*parent).second;parent=document.parent_of(*parent))owners.push_back(*parent);
    }
  return owners;
}
} // namespace

std::vector<DrawItem> particle_3d_capture_branch(const Document& document,const Uuid& id,const Particle3DShapeContext& context) {
  if(simulated(document,id))
    throw std::runtime_error("Simulated objects (physics, particles, Trail, Automata) cannot be 3D particle Shape sources.");
  std::unique_ptr<Particle3DShapeCapture> owned;
  auto* capture=context.capture;
  if(!capture){owned=std::make_unique<Particle3DShapeCapture>();capture=owned.get();}
  EvalDiagnostics diagnostics;
  EvalContext eval;eval.authored=context.authored?context.authored:&document;eval.sampled=&document;
  eval.frame=context.frame;eval.diagnostics=&diagnostics;
  std::vector<DrawItem> items;GeometryEvaluationContext geometry;geometry.quality=EvaluationQuality::final;
  // Geometry Outputs replace their objects' geometry (node-graphs.md): the branch's graphs
  // evaluate at the capture's frame and the capture draws their results.
  std::optional<GraphEvaluation> graphs;
  if(graphed_branch(document,id)) {
    const auto in_branch=[&](const Uuid& owner) {
      for(std::optional<Uuid> at=owner;at;at=document.parent_of(*at))
        if(*at==id)return true;
      return false;
    };
    graphs=evaluate_node_graphs(document,context.frame,eval.authored,nullptr,{},geometry,in_branch,{},{},-1,{},&eval);
  }
  const auto captured=capture->evaluator().capture_graph_branch(eval,document,id,context.frame,items,geometry,nullptr,
      graphs?&*graphs:nullptr,true);
  if(!captured.ok)throw std::runtime_error("3D particle Shape source: "+captured.message);
  std::size_t elements{};
  for(const auto& item:items)if(item.path)elements+=item.path->elements.size();
  if(elements>1000000)throw std::runtime_error("3D particle Shape source exceeds 1000000 evaluated path elements. Simplify the nested objects.");
  return items;
}

std::vector<Uuid> particle_3d_shape_owners(const Document& document,const Uuid& emitter) {return branch_owners(document,emitter,false);}
std::vector<Uuid> particle_3d_object_branch_owners(const Document& document,const Uuid& root) {return branch_owners(document,root,true);}
bool particle_3d_object_branch_evaluated(const Document& document,const Uuid& root) {return evaluated_branch(document,root,0);}

std::vector<Uuid> particle_3d_object_deformers(const Document& document,const Uuid& root) {
  std::vector<Uuid> chain;std::size_t deformed{};
  for(auto at=document.parent_of(root);at && chain.size()<4096;at=document.parent_of(*at)) {
    if(document.find_bend(*at)) {
      chain.push_back(*at);
      const auto* track=document.find_composed_read_animation_track(*at,kNodeEnabled);
      if(document.enabled_of(*at).value_or(true) ||
          (track && track->enabled && !track->keys.empty()))
        deformed=chain.size();
      continue;
    }
    const auto* group=document.find_group(*at);
    if(!group || group->particles_3d || !plain_group(*group))break;
    chain.push_back(*at);
  }
  chain.resize(deformed);
  return chain;
}

bool particle_3d_shape_evaluated(const Document& document,const Uuid& emitter) {
  const auto* group=document.find_group(emitter);
  return group && std::ranges::any_of(group->children,[&](const Uuid& child){return evaluated_branch(document,child,0);});
}

bool particle_3d_shape_time_driven(const Document& document,std::span<const Uuid> owners) {
  const std::unordered_set<Uuid> read(owners.begin(),owners.end());
  return playback_has_time_dependencies(document,[&](const Uuid& id){return read.contains(id);});
}

namespace {
// The Shape-table (kind 0 Fill, 1 Stroke) over collected pieces.
// `object` marks Object-mode tables (header word 5), so neither mode reuses the other's table.
// With Inherit Color a varying paint is sampled on a grid of 1/32 of the piece's extent: larger
// triangles and segments split so corner colours interpolate within it.
constexpr double kPaintSteps=32;
// The entries of a parametric 3D primitive's mesh (Piece::mesh): Fill each face by its area,
// Stroke each sharp edge (faces meeting at more than kParticle3DSharpEdgeDegrees, and open
// boundaries) by its length with the mean of its faces' normals as its outward normal. With
// `colors` the paint at each corner, read at the vertex's outline-frame XY.
template<class Entry>
void mesh_entries(const Piece& piece,Particle3DEmitFrom from,bool colors,std::vector<Entry>& entries,
    std::vector<std::array<std::array<float,4>,3>>& paint,Vector3& centroid,double& total) {
  const auto mesh=mapped_mesh(piece);
  const auto color=[&](std::uint32_t i) {
    const auto& v=piece.mesh->vertices[i];
    return particle_3d_paint_color(piece.paint,{v.x,v.y},0);
  };
  if(from==Particle3DEmitFrom::fill) {
    for(std::size_t f=0;f<mesh.triangles.size();++f) {
      const auto& t=mesh.triangles[f];
      const double area=.5*length(mesh.faces[f]);
      if(!(area>0) || !std::isfinite(area))continue;
      const auto a=mesh.points[t[0]],b=mesh.points[t[1]],c=mesh.points[t[2]];
      entries.push_back({a,b,c,area,true});
      total+=area;
      centroid={centroid.x+area*(a.x+b.x+c.x)/3,centroid.y+area*(a.y+b.y+c.y)/3,centroid.z+area*(a.z+b.z+c.z)/3};
      if(colors)paint.push_back({color(t[0]),color(t[1]),color(t[2])});
    }
    return;
  }
  // The faces on each edge, in first-seen order.
  struct Edge final { std::uint32_t faces{};std::size_t first{},second{}; };
  std::unordered_map<std::uint64_t,Edge> edges;
  edges.reserve(3*mesh.triangles.size());
  std::vector<std::uint64_t> order;
  for(std::size_t f=0;f<mesh.triangles.size();++f)
    for(unsigned e=0;e<3;++e) {
      const auto i=mesh.triangles[f][e],j=mesh.triangles[f][(e+1)%3];
      if(i==j)continue;
      const auto key=std::uint64_t(std::min(i,j))<<32|std::max(i,j);
      auto [edge,inserted]=edges.try_emplace(key);
      if(inserted){order.push_back(key);edge->second.first=f;}
      else if(edge->second.faces==1)edge->second.second=f;
      ++edge->second.faces;
    }
  const double smooth=std::cos(kParticle3DSharpEdgeDegrees*std::numbers::pi/180);
  for(const auto key:order) {
    const auto& edge=edges.at(key);
    const auto first=unit(mesh.faces[edge.first]);
    auto normal=first;
    if(edge.faces==2) {
      const auto second=unit(mesh.faces[edge.second]);
      if(dot(first,second)>=smooth)continue;
      normal=unit({first.x+second.x,first.y+second.y,first.z+second.z});
    }
    const auto i=std::uint32_t(key>>32),j=std::uint32_t(key);
    const auto a=mesh.points[i],b=mesh.points[j];
    const double size=length(b-a);
    if(!(size>0) || !std::isfinite(size) || !(length(normal)>0))continue;
    entries.push_back({a,b,normal,size,true});
    total+=size;
    if(colors)paint.push_back({color(i),color(j),std::array<float,4>{}});
  }
}
// The Stroke entries of a 3D Spline off its plane (Piece::curve): each sampled segment by its
// length. Outward is the side the flattened curve's winding gives, made perpendicular to the
// segment; a segment along the spline's own Z axis, which has no side there, takes its X axis.
template<class Entry>
void curve_entries(const Piece& piece,bool colors,std::vector<Entry>& entries,
    std::vector<std::array<std::array<float,4>,3>>& paint,double& total) {
  const auto ex=along(piece.local,1,0);
  for(const auto& line:piece.curve->lines) {
    const auto count=line.points.size();
    if(count<2)continue;
    double signed_area{};
    for(std::size_t i=0;i<count;++i) {
      const auto& p=line.points[i];
      const auto& q=line.points[(i+1)%count];
      signed_area+=p.x*q.y-q.x*p.y;
    }
    const double side=line.closed && signed_area<0?-1:1;
    const auto edges=line.closed?count:count-1;
    for(std::size_t i=0;i<edges;++i) {
      const auto& p=line.points[i];
      const auto& q=line.points[(i+1)%count];
      const auto a=at(piece.local,p),b=at(piece.local,q),edge=b-a;
      const double size=length(edge);
      if(!(size>0) || !std::isfinite(size))continue;
      auto outward=along(piece.local,side*(q.y-p.y),-side*(q.x-p.x));
      if(!(length(outward)>0))outward=ex;
      const double shared=dot(outward,edge)/(size*size);
      const auto normal=unit({outward.x-shared*edge.x,outward.y-shared*edge.y,outward.z-shared*edge.z});
      if(!(length(normal)>0))continue;
      entries.push_back({a,b,normal,size});
      total+=size;
      if(!colors)continue;
      const auto color=[&](const SpatialPoint& point){return particle_3d_paint_color(piece.paint,{point.x,point.y},0);};
      paint.push_back({color(p),color(q),std::array<float,4>{}});
    }
  }
}
std::shared_ptr<const Particle3DShapeSource> shape_table(const std::vector<Piece>& pieces,Particle3DEmitFrom from,
    const std::shared_ptr<const Particle3DShapeSource>& previous,std::size_t maximum_bytes,bool object,bool colors) {
  ContentHasher hash;hash << from << object << colors;hash_pieces(hash,pieces);
  const auto geometry=hash.finish().low;
  if(!colors && previous && previous->digest==geometry)return previous;
  // Entries: emitter-local a, b, c (Stroke: the outward normal) and weight, and whether it is
  // a mesh face or edge with an outward side; with colours the paint at each corner (Stroke: a
  // and b).
  struct Entry final { Vector3 a,b,c;double weight;bool oriented{}; };
  std::vector<Entry> entries;Vector3 centroid{};double total{};
  std::vector<std::array<std::array<float,4>,3>> paint;
  std::vector<std::array<Point,3>> triangles;
  for(const auto& piece:pieces) {
    const auto ex=along(piece.local,1,0),ey=along(piece.local,0,1),plane=cross(ex,ey);
    const double scale=std::max(length(ex),length(ey));
    if(!(scale>0) || !(length(plane)>0) || !std::isfinite(scale))continue;
    if(piece.mesh) {
      mesh_entries(piece,from,colors,entries,paint,centroid,total);
      continue;
    }
    if(piece.curve) {
      // Off its plane a 3D Spline has no inside to fill.
      if(from==Particle3DEmitFrom::stroke)curve_entries(piece,colors,entries,paint,total);
      continue;
    }
    const auto contours=flatten(piece.path,.25/scale);
    const auto bounds=piece.path.bounds;
    const double step=colors && piece.paint.entry && !piece.paint.uniform ? std::max(bounds.width,bounds.height)/kPaintSteps : 0.;
    const auto color=[&](Point p,double t){return particle_3d_paint_color(piece.paint,p,t);};
    if(from==Particle3DEmitFrom::fill) {
      triangles.clear();fill_triangles(contours,piece.path.fill_rule,triangles);
      const auto add=[&](const auto& self,Point p,Point q,Point r,int depth)->void {
        const double pq=std::hypot(q.x-p.x,q.y-p.y),qr=std::hypot(r.x-q.x,r.y-q.y),rp=std::hypot(p.x-r.x,p.y-r.y);
        if(step>0 && depth<24 && std::max({pq,qr,rp})>step) {
          // Split the longest edge at its middle.
          if(pq>=qr && pq>=rp){const Point m{(p.x+q.x)/2,(p.y+q.y)/2};self(self,p,m,r,depth+1);self(self,m,q,r,depth+1);}
          else if(qr>=rp){const Point m{(q.x+r.x)/2,(q.y+r.y)/2};self(self,q,m,p,depth+1);self(self,m,r,p,depth+1);}
          else {const Point m{(r.x+p.x)/2,(r.y+p.y)/2};self(self,r,m,q,depth+1);self(self,m,p,q,depth+1);}
          return;
        }
        const auto a=at(piece.local,p),b=at(piece.local,q),c=at(piece.local,r);
        const double area=.5*length(cross(b-a,c-a));if(!(area>0))return;
        entries.push_back({a,b,c,area});total+=area;
        centroid={centroid.x+area*(a.x+b.x+c.x)/3,centroid.y+area*(a.y+b.y+c.y)/3,centroid.z+area*(a.z+b.z+c.z)/3};
        if(colors)paint.push_back({color(p,0),color(q,0),color(r,0)});
      };
      for(const auto& t:triangles)add(add,t[0],t[1],t[2],0);
      continue;
    }
    for(const auto& contour:contours) {
      // Closed outlines: the interior lies left of the edges when the signed area is
      // positive, so outward is right; open paths use the right side.
      double signed_area{};
      for(std::size_t i=0;i<contour.points.size();++i) {
        const auto p=contour.points[i],q=contour.points[(i+1)%contour.points.size()];signed_area+=p.x*q.y-q.x*p.y;
      }
      const double side=contour.closed && signed_area<0?-1:1;
      const auto count=contour.closed?contour.points.size():contour.points.size()-1;
      // Along-curve gradients read the position along the contour.
      double perimeter{},walked{};
      for(std::size_t i=0;colors && i<count;++i) {
        const auto p=contour.points[i],q=contour.points[(i+1)%contour.points.size()];perimeter+=std::hypot(q.x-p.x,q.y-p.y);
      }
      for(std::size_t i=0;i<count;++i) {
        const auto p=contour.points[i],q=contour.points[(i+1)%contour.points.size()];
        const auto a=at(piece.local,p),b=at(piece.local,q),edge=b-a;const double size=length(edge);
        const double span=std::hypot(q.x-p.x,q.y-p.y);
        if(!(size>0)){walked+=span;continue;}
        auto normal=cross(edge,plane);const double n=length(normal);if(!(n>0)){walked+=span;continue;}
        normal={normal.x/n,normal.y/n,normal.z/n};
        if(dot(normal,along(piece.local,side*(q.y-p.y),-side*(q.x-p.x)))<0)normal={-normal.x,-normal.y,-normal.z};
        const auto parts=step>0?std::clamp(std::size_t(std::ceil(span/step)),std::size_t{1},std::size_t{1}<<16):std::size_t{1};
        for(std::size_t k=0;k<parts;++k) {
          const double u0=double(k)/double(parts),u1=double(k+1)/double(parts);
          const Point p0{p.x+u0*(q.x-p.x),p.y+u0*(q.y-p.y)},p1{p.x+u1*(q.x-p.x),p.y+u1*(q.y-p.y)};
          const auto a0=parts==1?a:at(piece.local,p0),b0=parts==1?b:at(piece.local,p1);
          entries.push_back({a0,b0,normal,size/double(parts)});total+=size/double(parts);
          if(colors) {
            const auto t=[&](double u){return perimeter>0?(walked+u*span)/perimeter:0.;};
            paint.push_back({color(p0,t(u0)),color(p1,t(u1)),std::array<float,4>{}});
          }
        }
        walked+=span;
      }
    }
  }
  if(entries.empty() || !(total>0) || !std::isfinite(total))return nullptr;
  const auto words=kParticleShapeHeaderWords+entries.size()*(kParticleShapeEntryWords+(colors?kParticleShapeColorWords:0));
  if(entries.size()>=(1U<<30) || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Shape emission needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+". Simplify the nested shapes.");
  // Vose alias table: each slot keeps its own entry with `probability`, else `alias`.
  const auto n=entries.size();std::vector<double> scaled(n);std::vector<std::uint32_t> alias(n),small,large;
  for(std::size_t i=0;i<n;++i){scaled[i]=entries[i].weight*double(n)/total;(scaled[i]<1?small:large).push_back(std::uint32_t(i));alias[i]=std::uint32_t(i);}
  while(!small.empty() && !large.empty()) {
    const auto s=small.back(),l=large.back();small.pop_back();
    alias[s]=l;scaled[l]-=1-scaled[s];
    if(scaled[l]<1){large.pop_back();small.push_back(l);}
  }
  for(const auto i:large)scaled[i]=1;
  for(const auto i:small)scaled[i]=1;
  auto result=std::make_shared<Particle3DShapeSource>();result->digest=geometry;
  auto& out=result->words;out.reserve(words);
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  out.push_back(std::uint32_t(n));out.push_back(from==Particle3DEmitFrom::fill?0U:1U);
  put(centroid.x/total);put(centroid.y/total);put(centroid.z/total);out.push_back(object?1U:0U);out.push_back(0U);
  // Stroke: the total length (header word 7) and each entry's start along it (its spare
  // word), in entry order, for Even births (particles_3d_frame.hpp, Particle3DBranching).
  const bool stroke=from==Particle3DEmitFrom::stroke;
  put(stroke?total:0.);
  double along=0;
  for(std::size_t i=0;i<n;++i) {
    const auto& e=entries[i];put(scaled[i]);out.push_back(alias[i]);
    for(const auto& v:{e.a,e.b,e.c}){put(v.x);put(v.y);put(v.z);}
    if(stroke)put(along);else out.push_back(0);
    along+=e.weight;
  }
  if(colors) {
    out[6]=std::uint32_t(out.size());
    for(std::size_t i=0;i<n;++i)
      for(std::size_t corner=0;corner<3;++corner) {
        auto half=particle_3d_half_color(paint[i][corner]);
        // A mesh entry's outward side (particles_3d_frame.hpp): bit 16 of its first blue word.
        if(corner==0 && entries[i].oriented)half[1]|=1U<<16;
        out.push_back(half[0]);
        out.push_back(half[1]);
      }
    // The colours are part of its identity: unchanged ones keep the previous table.
    ContentHasher colored;colored << geometry;
    for(std::size_t i=out[6];i<out.size();++i)colored << out[i];
    result->digest=colored.finish().low;
    if(previous && previous->digest==result->digest && previous->words==out)return previous;
  }
  return result;
}
} // namespace

std::shared_ptr<const Particle3DShapeSource> particle_3d_shape_source(const Document& document,
    const Uuid& emitter,Particle3DEmitFrom from,const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes,const Particle3DShapeContext& context,bool colors) {
  Collector collector{document,context,colors,from};
  if(const auto* group=document.find_group(emitter))
    for(const auto& child:group->children)collector.collect(child,{},0);
  return shape_table(collector.pieces,from,previous,maximum_bytes,false,colors);
}

std::shared_ptr<const Particle3DShapeSource> particle_3d_shape_points(const Document& document,
    const Uuid& owner,bool centers,const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes,const Particle3DShapeContext& context) {
  Collector collector{document,context,true,Particle3DEmitFrom::fill};
  if(const auto* group=document.find_group(owner))
    for(const auto& child:group->children)collector.collect(child,{},0);
  ContentHasher hash;hash << std::uint32_t(5) << centers;hash_pieces(hash,collector.pieces);
  // Each point with the two directions spanning its shape's plane (a mesh vertex: its tangent
  // plane, with the outward normal as their cross product) and its fill colour.
  struct Point3 final { Vector3 at,x,y;std::array<float,4> paint;bool oriented{}; };
  std::vector<Point3> points;
  std::vector<std::array<Point,3>> triangles;
  for(const auto& piece:collector.pieces) {
    const auto ex=along(piece.local,1,0),ey=along(piece.local,0,1);
    if(!(length(cross(ex,ey))>0))continue;
    const auto add=[&](Point p){points.push_back({at(piece.local,p),ex,ey,particle_3d_paint_color(piece.paint,p,0)});};
    if(piece.curve) {
      // A 3D Spline off its plane: its anchors keep their Z, and it has no fill to take a centre from.
      if(centers)continue;
      for(const auto& anchor:piece.curve->anchors)
        points.push_back({at(piece.local,anchor),ex,ey,particle_3d_paint_color(piece.paint,{anchor.x,anchor.y},0)});
      continue;
    }
    if(piece.mesh) {
      const auto mesh=mapped_mesh(piece);
      // A point oriented by `normal`: its tangent plane spans x and y, with x cross y outward.
      const auto oriented=[&](Vector3 at,Vector3 normal,std::array<float,4> color) {
        normal=unit(normal);
        if(!(length(normal)>0)) {
          points.push_back({at,ex,ey,color});
          return;
        }
        const auto x=unit(cross(std::abs(normal.z)<.9?Vector3{0,0,1}:Vector3{1,0,0},normal));
        points.push_back({at,x,cross(normal,x),color,true});
      };
      const auto color=[&](std::uint32_t i) {
        const auto& v=piece.mesh->vertices[i];
        return particle_3d_paint_color(piece.paint,{v.x,v.y},0);
      };
      if(centers) {
        // Each face's centroid, as Polygon Centers reads a 3D object (7.4).
        for(std::size_t f=0;f<mesh.triangles.size();++f) {
          const auto& t=mesh.triangles[f];
          if(!(length(mesh.faces[f])>0))continue;
          const auto &p=mesh.points[t[0]],&q=mesh.points[t[1]],&r=mesh.points[t[2]];
          std::array<float,4> mean{};
          for(const auto i:t)
            for(std::size_t k=0;k<4;++k)mean[k]+=color(i)[k]/3;
          oriented({(p.x+q.x+r.x)/3,(p.y+q.y+r.y)/3,(p.z+q.z+r.z)/3},mesh.faces[f],mean);
        }
        continue;
      }
      for(std::uint32_t i=0;i<mesh.points.size();++i)oriented(mesh.points[i],mesh.normals[i],color(i));
      continue;
    }
    if(centers) {
      // The area centroid of the piece's fill.
      const double scale=std::max(length(ex),length(ey));
      triangles.clear();fill_triangles(flatten(piece.path,.25/scale),piece.path.fill_rule,triangles);
      double area{};Point centre{};
      for(const auto& t:triangles) {
        const double a=.5*std::abs((t[1].x-t[0].x)*(t[2].y-t[0].y)-(t[2].x-t[0].x)*(t[1].y-t[0].y));
        area+=a;centre.x+=a*(t[0].x+t[1].x+t[2].x)/3;centre.y+=a*(t[0].y+t[1].y+t[2].y)/3;
      }
      if(area>0 && std::isfinite(area))add({centre.x/area,centre.y/area});
      continue;
    }
    // Anchor points: each element's end point; a closing point equal to its contour's start is
    // the same anchor.
    std::optional<Point> start;
    for(std::size_t index=0;index<piece.path.elements.size();++index) {
      const auto& element=piece.path.elements[index];
      Point end{};
      switch(element.verb) {
        case PathVerb::move: start=element.points[0];add(element.points[0]);continue;
        case PathVerb::line: end=element.points[0];break;
        case PathVerb::quadratic: end=element.points[1];break;
        case PathVerb::cubic: end=element.points[2];break;
        case PathVerb::close: continue;
      }
      const bool closing=index+1<piece.path.elements.size() && piece.path.elements[index+1].verb==PathVerb::close;
      if(closing && start && std::hypot(end.x-start->x,end.y-start->y)<=1e-9)continue;
      add(end);
    }
  }
  if(points.empty())return nullptr;
  const auto words=kParticleShapeHeaderWords+points.size()*(kParticleShapeEntryWords+kParticleShapeColorWords);
  if(points.size()>=(1U<<30) || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Form needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of target table; the simulation input limit leaves "+std::to_string(maximum_bytes)+". Simplify the nested shapes.");
  auto result=std::make_shared<Particle3DShapeSource>();
  auto& out=result->words;out.reserve(words);
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  Vector3 centroid{};
  for(const auto& point:points)centroid={centroid.x+point.at.x,centroid.y+point.at.y,centroid.z+point.at.z};
  const double n=double(points.size());
  out.push_back(std::uint32_t(points.size()));out.push_back(5U);
  put(centroid.x/n);put(centroid.y/n);put(centroid.z/n);out.push_back(0U);out.push_back(0U);put(0.);
  for(std::size_t i=0;i<points.size();++i) {
    put(1.);out.push_back(std::uint32_t(i));
    for(const auto& v:{points[i].at,points[i].x,points[i].y}){put(v.x);put(v.y);put(v.z);}
    out.push_back(0U);
  }
  out[6]=std::uint32_t(out.size());
  for(const auto& point:points) {
    const auto half=particle_3d_half_color(point.paint);
    out.push_back(half[0]);out.push_back(half[1]|(point.oriented?1U<<16:0U));
    for(int k=0;k<4;++k)out.push_back(0U);
  }
  for(const auto word:out)hash << word;
  result->digest=hash.finish().low;
  if(previous && previous->digest==result->digest && previous->words==out)return previous;
  return result;
}

std::shared_ptr<const Particle3DShapeSource> particle_3d_object_shape_source(const Document& document,
    const Uuid& root,Particle3DEmitFrom from,const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes,const Particle3DShapeContext& context,bool inherit_color) {
  Collector collector{document,context,inherit_color,from};
  // Under deformer parents the source births as drawn: capture through the outermost one.
  if(const auto chain=particle_3d_object_deformers(document,root);!chain.empty())collector.capture(root,{},&chain.back());
  else collector.collect(root,{},0,false);
  return shape_table(collector.pieces,from,previous,maximum_bytes,true,inherit_color);
}

namespace {
// What a Path Field's table adds to a Follow Path table.
struct PathFieldTable final {
  std::array<double,4> stretch{1,0,0,1}; // Applied to each point's XY.
  bool closed{}; // Close every contour, as a Closed Path Field reads it.
  bool arcs{}; // Append each segment's start along the whole path, as a fraction of its length.
  // Where a 3D Spline's local Z axis lands in the table's frame (SpatialPathFrame::depth).
  std::array<double,3> depth{0,0,1};
};
std::shared_ptr<const Particle3DPath> build_path_table(const std::vector<Piece>& pieces,std::uint64_t digest,
    std::size_t maximum_bytes,const PathFieldTable& options={}) {
  // Contours in the owner's frame, without repeated points.
  struct Line final { std::vector<Vector3> points; bool closed{}; };
  std::vector<Line> lines;std::size_t count{};
  const auto& stretch=options.stretch;
  // Adds `q` to `line` in the table's frame, unless it repeats the point before it.
  const auto append=[&](Line& line,Vector3 q) {
    const auto x=q.x;
    q.x=double(float(stretch[0]*x+stretch[1]*q.y));q.y=double(float(stretch[2]*x+stretch[3]*q.y));
    if(line.points.empty() || length(q-line.points.back())>0)line.points.push_back(q);
  };
  const auto keep=[&](Line&& line) {
    if(line.closed && line.points.size()>1 && !(length(line.points.back()-line.points.front())>0))line.points.pop_back();
    if(line.points.size()<2)return;
    if(line.points.size()<3)line.closed=false;
    count+=line.closed?line.points.size():line.points.size()-1;
    lines.push_back(std::move(line));
  };
  for(const auto& piece:pieces) {
    const double scale=std::max(length(along(piece.local,1,0)),length(along(piece.local,0,1)));
    if(!(scale>0) || !std::isfinite(scale))continue;
    if(piece.curve) {
      // A 3D Spline off its plane: its own points, with local Z carried along `depth`.
      const auto& depth=options.depth;
      for(const auto& contour:piece.curve->lines) {
        Line line;line.closed=contour.closed || options.closed;
        for(const auto& point:contour.points) {
          const SpatialPoint lifted{point.x+point.z*depth[0],point.y+point.z*depth[1],point.z*depth[2]};
          append(line,at(piece.local,lifted));
        }
        keep(std::move(line));
      }
      continue;
    }
    for(const auto& contour:flatten(piece.path,.25/scale)) {
      Line line;line.closed=contour.closed || options.closed;
      for(const auto& point:contour.points)append(line,at(piece.local,point));
      keep(std::move(line));
    }
  }
  if(!count)return nullptr;
  // Balanced three-level grouping: g children per box, at most g top boxes.
  const auto g=std::max<std::size_t>(8,std::size_t(std::ceil(std::cbrt(double(count))-1e-9)));
  const auto chunks=(count+g-1)/g,tops=(chunks+g-1)/g;
  const auto table_words=kParticlePathHeaderWords+(tops+chunks)*kParticlePathBoxWords+count*kParticlePathSegmentWords;
  const auto words=table_words+(options.arcs?count+1+6:0); // Arc fractions, then the whole table's box.
  if(count>(1U<<18) || words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Follow Path needs "+std::to_string(count)+" path segments ("+
        std::to_string(words*sizeof(std::uint32_t))+" bytes); the limit is 262144 segments within the "+
        std::to_string(maximum_bytes)+" bytes the simulation input limit leaves. Simplify the nested paths.");
  auto result=std::make_shared<Particle3DPath>();result->digest=digest;
  auto& out=result->words;out.assign(words,0);
  out[0]=std::uint32_t(count);out[1]=std::uint32_t(g);out[2]=std::uint32_t(chunks);out[3]=std::uint32_t(tops);
  // Word 4: where the arc fractions start, zero without them; the whole table's box follows
  // them. Word 5: 1 for Even-Odd fill.
  if(options.arcs)out[4]=std::uint32_t(table_words);
  if(!pieces.empty())out[5]=pieces.front().path.fill_rule==FillRule::even_odd?1U:0U;
  const auto f=[](double value){return std::bit_cast<std::uint32_t>(float(value));};
  const auto unit=[](Vector3 v){const double n=length(v);return n>0?Vector3{v.x/n,v.y/n,v.z/n}:v;};
  const auto segments=kParticlePathHeaderWords+(tops+chunks)*kParticlePathBoxWords;
  std::size_t at_segment{};
  for(const auto& line:lines) {
    const auto n=line.points.size(),edges=line.closed?n:n-1,first=at_segment;
    const auto point=[&](std::size_t i){return line.points[i%n];};
    // Vertex tangents: the mean of the adjacent edge directions, one edge at open ends.
    const auto tangent=[&](std::size_t i) {
      const bool has_in=line.closed || i>0,has_out=line.closed || i+1<n;
      Vector3 sum{};
      if(has_in){const auto d=unit(point(i)-point(i+n-1));sum={sum.x+d.x,sum.y+d.y,sum.z+d.z};}
      if(has_out){const auto d=unit(point(i+1)-point(i));sum={sum.x+d.x,sum.y+d.y,sum.z+d.z};}
      const auto t=unit(sum);
      return length(t)>0?t:unit(point(i+1)-point(i)); // A full reversal keeps the outgoing edge.
    };
    for(std::size_t i=0;i<edges;++i,++at_segment) {
      const auto a=point(i),b=point(i+1),ta=tangent(i),tb=tangent((i+1)%n);
      auto* w=out.data()+segments+at_segment*kParticlePathSegmentWords;
      for(const auto& v:{a,b,ta,tb}){*w++=f(v.x);*w++=f(v.y);*w++=f(v.z);}
      // Bits 0/1: a starts / b ends an open contour; bits 2/3: b / a joins the other end of
      // a closed one. The last word is the segment at the contour's other end.
      const bool head=i==0,tail=i+1==edges;
      const std::uint32_t flags=line.closed?(tail?4U:0U)|(head?8U:0U):(head?1U:0U)|(tail?2U:0U);
      *w++=flags;*w++=std::uint32_t(head?first+edges-1:tail?first:at_segment);
    }
  }
  // Boxes: chunks over consecutive segments, tops over consecutive chunks.
  const auto box=[&](std::size_t entry,std::size_t first,std::size_t children,const auto& corner) {
    std::array<double,3> low{INFINITY,INFINITY,INFINITY},high{-INFINITY,-INFINITY,-INFINITY};
    for(std::size_t c=first;c<first+children;++c)
      for(std::size_t k=0;k<2;++k) {
        const auto v=corner(c,k);
        for(std::size_t axis=0;axis<3;++axis){low[axis]=std::min(low[axis],v[axis]);high[axis]=std::max(high[axis],v[axis]);}
      }
    auto* w=out.data()+entry;
    for(double v:low)*w++=f(v);
    for(double v:high)*w++=f(v);
    *w++=std::uint32_t(first);*w=std::uint32_t(children);
  };
  const auto chunk_words=kParticlePathHeaderWords+tops*kParticlePathBoxWords;
  const auto read=[&](std::size_t word){return double(std::bit_cast<float>(out[word]));};
  if(options.arcs) {
    double walked{};
    std::vector<double> lengths;lengths.reserve(count+1);lengths.push_back(0);
    for(std::size_t s=0;s<count;++s) {
      const auto o=segments+s*kParticlePathSegmentWords;
      walked+=std::hypot(read(o+3)-read(o),read(o+4)-read(o+1),read(o+5)-read(o+2));
      lengths.push_back(walked);
    }
    for(std::size_t s=0;s<=count;++s)out[table_words+s]=f(walked>0?lengths[s]/walked:0.);
    std::array<double,6> bounds{INFINITY,INFINITY,INFINITY,-INFINITY,-INFINITY,-INFINITY};
    for(std::size_t s=0;s<count;++s)
      for(std::size_t k=0;k<2;++k)
        for(std::size_t axis=0;axis<3;++axis) {
          const auto value=read(segments+s*kParticlePathSegmentWords+k*3+axis);
          bounds[axis]=std::min(bounds[axis],value);bounds[axis+3]=std::max(bounds[axis+3],value);
        }
    for(std::size_t i=0;i<6;++i)out[table_words+count+1+i]=f(bounds[i]);
  }
  for(std::size_t c=0;c<chunks;++c)
    box(chunk_words+c*kParticlePathBoxWords,c*g,std::min(g,count-c*g),[&](std::size_t s,std::size_t k) {
      const auto o=segments+s*kParticlePathSegmentWords+k*3;return std::array{read(o),read(o+1),read(o+2)};
    });
  for(std::size_t t=0;t<tops;++t)
    box(kParticlePathHeaderWords+t*kParticlePathBoxWords,t*g,std::min(g,chunks-t*g),[&](std::size_t c,std::size_t k) {
      const auto o=chunk_words+c*kParticlePathBoxWords+k*3;return std::array{read(o),read(o+1),read(o+2)};
    });
  return result;
}
}
std::shared_ptr<const Particle3DPath> particle_3d_path_source(const Document& document,const Uuid& owner,
    const std::shared_ptr<const Particle3DPath>& previous,std::size_t maximum_bytes,const Particle3DShapeContext& context) {
  Collector collector{document,context};
  if(const auto* group=document.find_group(owner))
    for(const auto& child:group->children)collector.collect(child,{},0);
  ContentHasher hash;hash << std::string_view("follow_path");hash_pieces(hash,collector.pieces);
  const auto digest=hash.finish().low;
  if(previous && previous->digest==digest)return previous;
  return build_path_table(collector.pieces,digest,maximum_bytes);
}
std::shared_ptr<const Particle3DPath> particle_3d_field_path_source(const Document& document,const Uuid& object,
    const std::array<double,4>& stretch,const std::array<double,3>& depth,bool closed,
    const std::shared_ptr<const Particle3DPath>& previous,
    std::size_t maximum_bytes,const Particle3DShapeContext& context) {
  Collector collector{document,context};
  collector.collect(object,{},0,false);
  ContentHasher hash;hash << std::string_view("field_path") << closed;
  for(const double value:stretch)hash << value;
  for(const double value:depth)hash << value;
  hash_pieces(hash,collector.pieces);
  const auto digest=hash.finish().low;
  if(previous && previous->digest==digest)return previous;
  return build_path_table(collector.pieces,digest,maximum_bytes,{stretch,closed,true,depth});
}
std::shared_ptr<const Particle3DSprite> particle_3d_sprite_source(const Document& document,const Uuid& sprite,
    const Particle3DShapeContext& context) {
  const auto* group=document.find_group(sprite);
  if(!group)return nullptr;
  static std::atomic<std::uint64_t> serial{};
  auto result=std::make_shared<Particle3DSprite>();result->serial=++serial;
  std::optional<Rect> bounds;std::size_t elements{};
  std::unique_ptr<Particle3DShapeCapture> owned;auto* capture=context.capture;
  for(const auto& child:group->children) {
    if(!document.enabled_of(child).value_or(true) || document.visibility_of(child)==Visibility::off || document.masks.find(child))continue;
    if(const auto* nested=document.find_group(child);nested && nested->particles_3d)continue;
    if(simulated(document,child))
      throw std::runtime_error("Simulated objects (physics, particles, Trail, Automata) cannot be 3D particle Sprite frames.");
    if(!capture){owned=std::make_unique<Particle3DShapeCapture>();capture=owned.get();}
    EvalDiagnostics diagnostics;
    EvalContext eval;eval.authored=context.authored?context.authored:&document;eval.sampled=&document;
    eval.frame=context.frame;eval.diagnostics=&diagnostics;
    // Drawn as the canvas draws it at this frame: FX Fields, masks and filter scopes bound.
    std::string error;
    auto captured=capture->evaluator().capture_drawable_branch(eval,document,child,context.frame,error,true);
    if(!captured)throw std::runtime_error("3D particle Sprite frame: "+error);
    for(const auto& item:captured->items) {
      if(item.path)elements+=item.path->elements.size();
      if(item.visual_bounds.width>0 && item.visual_bounds.height>0)
        bounds=bounds?united(*bounds,item.visual_bounds):item.visual_bounds;
    }
    if(elements>1000000)throw std::runtime_error("3D particle Sprite exceeds 1000000 evaluated path elements. Simplify its frames.");
    auto scene=std::make_shared<EvaluatedScene>(std::move(*captured));
    scene->quality=EvaluationQuality::final;scene->paint_identity=std::make_shared<const std::uint8_t>(0);
    // An unbounded transparent board, as Pattern layers use: the frame draws without board clipping.
    constexpr double reach=1.0e6;
    EvaluatedArtboard board;board.id=scene->items.empty()?Uuid{}:scene->items.front().artboard_owner;
    board.width=board.height=2*reach;board.transform.position={-reach,-reach};board.color=Color{0,0,0,0};
    board.world_bounds={-reach,-reach,2*reach,2*reach};
    scene->artboards.assign(1,board);scene->artboard_bounds=board.world_bounds;
    scene->artboard_width=scene->artboard_height=2*reach;scene->artboard_transform=board.transform;scene->artboard_color=board.color;
    scene->full_redraw=false;
    result->frames.push_back(std::move(scene));
  }
  if(result->frames.empty() || !bounds)return nullptr;
  const double side=std::max(bounds->width,bounds->height);
  result->bounds={bounds->x+.5*(bounds->width-side),bounds->y+.5*(bounds->height-side),side,side};
  return result;
}
} // namespace vecto::core
