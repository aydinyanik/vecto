#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::physics::flip {
std::optional<double> prescribed_boundary_axis(const Grid& grid,Point p,int axis,bool wedged) {
  // A sub-cell slit between fixed/prescribed walls has no normal fluid DOF.
  // Enforce that normal velocity directly, retaining the particle's area and
  // tangential momentum rather than deleting liquid from narrow channels.
  const double h=grid.settings.cell_size;
  const auto& cell=grid.cells[std::size_t(int(p.y/h)*grid.settings.columns+int(p.x/h))];
  std::array<double,2> velocity{};
  for(int side=0;side<2;++side) {
    const auto& face=grid.faces[cell.faces[axis*2+side]];
    if(face.open>1e-12)return {};
    if(tank_wall(grid.settings,face))continue;
    for(const auto& term:face.boundary) {
      const auto& body=grid.boundaries->bodies[term.body];
      if(!wedged&&(body.inverse_mass>0||body.inverse_inertia>0))return {};
      velocity[side]+=(dot(term.jacobian.linear,body.velocity.linear)+term.jacobian.angular*body.velocity.angular)/h;
    }
  }
  if(!wedged&&std::abs(velocity[0]-velocity[1])>1e-8)return {};
  return (velocity[0]+velocity[1])*.5;
}
void extend_boundary_stencil(const Grid& grid,Point p,int axis,std::array<Weight,4>& weights) {
  // Aggregate an under-resolved cut-cell component into nearby visible fluid
  // faces in the same open-face-connected liquid component. Mass and momentum
  // still use a normalized partition; no particles or carried area are deleted.
  const auto& s=grid.settings;const double h=s.cell_size;
  const int x=int(p.x/h),y=int(p.y/h);
  std::vector<int> cells{y*s.columns+x};std::vector<std::pair<double,int>> faces;
  for(std::size_t at=0;at<cells.size();++at)for(const auto id:grid.cells[cells[at]].faces) {
    const auto& f=grid.faces[id];if(f.open<=1e-12)continue;
    const double distance=length(sub(f.center,p));if(distance>4*h)continue;
    if(f.axis==axis)faces.emplace_back(distance,id);
    const int other=f.negative==cells[at]?f.positive:f.negative;
    if(other>=0&&grid.cells[other].active&&std::ranges::find(cells,other)==cells.end())cells.push_back(other);
  }
  if(faces.empty()) {
    // A particle pressed into a fully covered cell has no open-face path. Use
    // the nearest open faces bordering liquid; the sweep then returns it.
    for(int j=std::max(0,y-4);j<=std::min(s.rows-1,y+4);++j)for(int i=std::max(0,x-4);i<=std::min(s.columns-1,x+4);++i)
      for(const auto id:grid.cells[j*s.columns+i].faces) {
        const auto& f=grid.faces[id];if(f.axis!=axis||f.open<=1e-12)continue;
        if(!((f.negative>=0&&grid.cells[f.negative].active)||(f.positive>=0&&grid.cells[f.positive].active)))continue;
        if(const double distance=length(sub(f.center,p));distance<=4*h)faces.emplace_back(distance,id);
      }
  }
  std::ranges::sort(faces);faces.erase(std::unique(faces.begin(),faces.end()),faces.end());double total{};weights={};
  for(std::size_t i=0;i<std::min(faces.size(),weights.size());++i){weights[i]={faces[i].second,1/std::max(faces[i].first,1e-8)};total+=weights[i].value;}
  if(total>0)for(auto& w:weights)w.value/=total;
}
namespace {
void term(std::vector<BoundaryTerm>& terms,std::size_t body,Point linear,double angular) {
  const auto found=std::ranges::find(terms,body,&BoundaryTerm::body);
  if(found==terms.end())terms.push_back({body,{linear,angular}});
  else {found->jacobian.linear=add(found->jacobian.linear,linear);found->jacobian.angular+=angular;}
}
void face_term(const Boundaries& input,const BoundaryPolygon& polygon,Point center,Point normal,
               std::vector<BoundaryTerm>& terms) {
  const auto body=polygon.vertices.front().body;
  if(std::ranges::all_of(polygon.vertices,[&](const auto& v){return v.body==body;})) {
    term(terms,body,normal,cross(sub(center,input.bodies[body].center),normal));return;
  }
  // Deforming triangles interpolate the same material-node velocities used by
  // the solid solver. An edge never transfers its entire load to its first node.
  const auto a=polygon.vertices[0].position,b=polygon.vertices[1].position,c=polygon.vertices[2].position;
  const double area=cross(sub(b,a),sub(c,a));
  const double v=cross(sub(center,a),sub(c,a))/area,w=cross(sub(b,a),sub(center,a))/area;
  const std::array weights{1-v-w,v,w};
  for(std::size_t i=0;i<3;++i)term(terms,polygon.vertices[i].body,mul(normal,weights[i]),0);
}
std::vector<std::size_t> candidates(const Grid& grid,const Face& face) {
  std::vector<std::size_t> result;
  for(auto index:{face.negative,face.positive})if(index>=0)
    result.insert(result.end(),grid.boundary_cells[index].begin(),grid.boundary_cells[index].end());
  std::ranges::sort(result);result.erase(std::unique(result.begin(),result.end()),result.end());return result;
}
}
void prepare_boundary_index(Grid& grid) {
  grid.boundary_cells.resize(grid.cells.size());
  for(auto& cell:grid.boundary_cells)cell.clear();
  std::size_t entries{};const auto& s=grid.settings;
  for(std::size_t n=0;n<grid.boundaries->polygons.size();++n) {
    const auto& polygon=grid.boundaries->polygons[n];
    Point low=polygon.vertices.front().position,high=low;
    for(const auto& v:polygon.vertices) {
      low={std::min(low.x,v.position.x),std::min(low.y,v.position.y)};
      high={std::max(high.x,v.position.x),std::max(high.y,v.position.y)};
    }
    const int x0=std::max(0,int(std::floor(low.x/s.cell_size-1e-8)));
    const int y0=std::max(0,int(std::floor(low.y/s.cell_size-1e-8)));
    const int x1=std::min(s.columns-1,int(std::floor(high.x/s.cell_size+1e-8)));
    const int y1=std::min(s.rows-1,int(std::floor(high.y/s.cell_size+1e-8)));
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x) {
      if(++entries>524288)throw std::runtime_error("FLIP: collider/grid overlap budget exhausted");
      grid.boundary_cells[std::size_t(y*s.columns+x)].push_back(n);
    }
  }
}
void cut_boundary_face(Grid& grid,Face& face) {
  const double h=grid.settings.cell_size;face.location=face.center;
  Point a=face.center,b=a;if(face.axis){a.x-=h*.5;b.x+=h*.5;}else{a.y-=h*.5;b.y+=h*.5;}
  const auto near=[&](int index){return index>=0&&!grid.boundary_cells[index].empty();};
  if(!near(face.negative)&&!near(face.positive)) {
    // No collider overlaps either cell: the same fully open result without scratch.
    face.open=h;face.center=add(a,mul(sub(b,a),.5));return;
  }
  struct Interval{double first,last;std::size_t polygon;};
  std::vector<Interval> intervals;std::vector<double> ends{0,1};
  for(const auto n:candidates(grid,face)) {
    double first{},last{};
    if(intersects(grid.boundaries->polygons[n],a,b,first,last)) {
      intervals.push_back({first,last,n});ends.push_back(first);ends.push_back(last);
    }
  }
  std::ranges::sort(ends);ends.erase(std::unique(ends.begin(),ends.end()),ends.end());
  double open=0;Point moment{};
  for(std::size_t i=1;i<ends.size();++i) {
    const double middle=(ends[i]+ends[i-1])*.5,width=ends[i]-ends[i-1];
    const auto center=add(a,mul(sub(b,a),middle));
    const auto solid=std::ranges::find_if(intervals,[&](const auto& v){return middle>=v.first&&middle<=v.last;});
    if(solid==intervals.end()){open+=width;moment=add(moment,mul(center,width));}
    else face_term(*grid.boundaries,grid.boundaries->polygons[solid->polygon],center,
                    face.axis?Point{0,h*width}:Point{h*width,0},face.boundary);
  }
  face.open=open*h;if(open>1e-12)face.center=mul(moment,1/open);
}
void cut_boundary_cell(Grid& grid,std::size_t index) {
  auto& cell=grid.cells[index];const double h=grid.settings.cell_size,epsilon=h*1e-8;
  const Point low{double(index%grid.settings.columns)*h,double(index/grid.settings.columns)*h},high=add(low,{h,h});
  const auto& candidates=grid.boundary_cells[index];
  for(const auto n:candidates) {
    const auto& polygon=grid.boundaries->polygons[n];
    for(std::size_t edge=0;edge<polygon.vertices.size();++edge) {
      const auto& a=polygon.vertices[edge];const auto& b=polygon.vertices[(edge+1)%polygon.vertices.size()];
      const auto vector=sub(b.position,a.position);const double extent=length(vector);
      if(extent<1e-14)continue;
      const Point outward{vector.y/extent,-vector.x/extent};double first{},last{};
      if(!clip_segment(a.position,b.position,low,high,first,last))continue;
      const auto test=add(add(a.position,mul(vector,(first+last)*.5)),mul(outward,epsilon));
      if(test.x<low.x||test.y<low.y||test.x>high.x||test.y>high.y)continue;
      // Subtract covered portions, including internal edges of convex pieces or
      // soft triangles. Only the union's exposed boundary exchanges pressure.
      std::vector<std::pair<double,double>> covered;
      std::vector<double> cuts{first,last};
      for(const auto other:candidates)if(other!=n) {
        double begin{},end{};
        if(intersects(grid.boundaries->polygons[other],add(a.position,mul(outward,epsilon)),
                      add(b.position,mul(outward,epsilon)),begin,end)) {
          begin=std::max(begin,first);end=std::min(end,last);
          if(begin<end){covered.emplace_back(begin,end);cuts.push_back(begin);cuts.push_back(end);}
        }
      }
      std::ranges::sort(cuts);
      for(std::size_t i=1;i<cuts.size();++i) {
        const double mid=(cuts[i]+cuts[i-1])*.5;
        if(std::ranges::any_of(covered,[&](const auto& v){return mid>=v.first&&mid<=v.second;}))continue;
        const Point normal=mul(outward,-extent*(cuts[i]-cuts[i-1]));
        const auto center=add(a.position,mul(vector,mid));
        if(a.body==b.body)term(cell.boundary,a.body,normal,cross(sub(center,grid.boundaries->bodies[a.body].center),normal));
        else {term(cell.boundary,a.body,mul(normal,1-mid),0);term(cell.boundary,b.body,mul(normal,mid),0);}
      }
    }
  }
}
} // namespace vecto::physics::flip
