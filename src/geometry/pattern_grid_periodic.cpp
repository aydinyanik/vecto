#include "pattern_grid_geometry.hpp"
#include "vecto/core/pattern_grid.hpp"

#include <algorithm>
#include <map>

namespace vecto::core::pattern_grid_detail {
namespace {
Polygon regular(Point c, double radius, int count, double phase=0) {
  Polygon p;for(int i=0;i<count;++i)p.push_back(add(c,rotate({radius,0},phase+2*pi*i/count)));
  return p;
}
void brick(Mesh& mesh,const PatternGridIntent& g,Rect r) {
  const double length=g.brick_ratio;
  const auto ys=range(r.y,r.y+r.height,1);
  if(g.bond==BrickBond::basket) {
    const int pieces=std::max(1,static_cast<int>(std::round(length)));
    const int half_window=static_cast<int>((std::sqrt(double(cell_budget)/pieces)-1)/2);
    const auto columns=range(r.x,r.x+r.width,length,half_window);
    const auto rows=range(r.y,r.y+r.height,length,half_window);
    for(int j=rows.first;j<=rows.last;++j)for(int i=columns.first;i<=columns.last;++i)
      for(int k=0;k<pieces;++k) {
        const double strip=length/pieces;
        mesh.add((i+j)%2==0?rectangle(i*length,j*length+k*strip,length,strip):
            rectangle(i*length+k*strip,j*length,strip,length), i+2*j+k);
      }
    return;
  }
  if(g.bond==BrickBond::herringbone) {
    // Each oblique lattice unit is an L of two equal rectangles. The two
    // translations (L+1,L-1),(-1,1) tile the plane for any authored ratio L.
    double u0=1e100,u1=-1e100,v0=1e100,v1=-1e100;
    for(auto p:rectangle(r.x,r.y,r.width,r.height)) {
      const double u=(p.x+p.y)/(2*length),v=p.y-u*(length-1);
      u0=std::min(u0,u);u1=std::max(u1,u);v0=std::min(v0,v);v1=std::max(v1,v);
    }
    const auto us=range(u0,u1,1),vs=range(v0,v1,1);
    for(int j=vs.first;j<=vs.last;++j)for(int i=us.first;i<=us.last;++i) {
      const double x=i*(length+1)-j,y=i*(length-1)+j;
      mesh.add(rectangle(x,y,length,1),i+2*j);mesh.add(rectangle(x+length,y,1,length),i+2*j+1);
    }
    return;
  }
  const std::array<double,4> offsets{g.row_offset_1,g.row_offset_2,g.row_offset_3,g.row_offset_4};
  for(int j=ys.first;j<=ys.last;++j) {
    const int parity=(j%2+2)%2;
    const double shift=g.bond==BrickBond::stack?0:g.bond==BrickBond::custom?
        offsets[static_cast<std::size_t>((j%static_cast<int>(g.repeat)+g.repeat)%g.repeat)]:
        g.bond==BrickBond::running?j*g.stagger:parity*.5;
    if(g.bond==BrickBond::flemish) {
      const double offset=parity*(length+1)*.5;
      const auto cols=range(r.x-offset,r.x+r.width-offset,length+1);
      for(int i=cols.first;i<=cols.last;++i) {
        const double x=i*(length+1)+offset;
        mesh.add(rectangle(x,j,length,1),2*i+j,0);mesh.add(rectangle(x+length,j,1,1),2*i+j+1,1);
      }
    } else {
      const double step=g.bond==BrickBond::english&&parity?1:length;
      const auto cols=range(r.x-shift*step,r.x+r.width-shift*step,step);
      for(int i=cols.first;i<=cols.last;++i)
        mesh.add(rectangle((i+shift)*step,j,step,1),i+2*j,g.bond==BrickBond::english?parity:0);
    }
  }
}

void snub(Mesh& mesh,Rect r,bool dual) {
  // Alternation of the bipartite 4.8.8 graph. This cut makes the new
  // triangles equilateral; the dual's degree-five cells are Cairo pentagons.
  const double t=(root3-1)/2;
  const auto xs=range(r.x,r.x+r.width,1,51),ys=range(r.y,r.y+r.height,1,51);
  std::vector<Polygon> faces;
  for(int j=ys.first;j<=ys.last;++j)for(int i=xs.first;i<=xs.last;++i) {
    const std::array<Point,8> p{{{i+t,double(j)},{i+1-t,double(j)},{double(i+1),j+t},
        {double(i+1),j+1-t},{i+1-t,double(j+1)},{i+t,double(j+1)},
        {double(i),j+1-t},{double(i),j+t}}};
    const int parity=((i+j)%2+2)%2;
    Polygon square;for(int k=parity;k<8;k+=2)square.push_back(p[k]);faces.push_back(std::move(square));
    if(parity==0) {
      faces.push_back({p[0],p[2],{double(i+1),j-t}});
      faces.push_back({p[2],p[4],{i+1+t,double(j+1)}});
    } else {
      faces.push_back({p[7],p[1],{double(i),j-t}});
      faces.push_back({p[1],p[3],{i+1+t,double(j)}});
    }
  }
  if(!dual) {
    for(auto& p:faces) {
      const auto c=center(p);
      const auto type=p.size()==4?0u:1u;
      const auto parity=static_cast<std::int64_t>(std::floor(c.x)+std::floor(c.y));
      mesh.add(std::move(p),type==0?0:1+(parity%2+2)%2,type);
    }
    return;
  }
  using Key=std::pair<std::int64_t,std::int64_t>;
  struct Vertex { Point point;Polygon centers; };
  std::map<Key,Vertex> vertices;
  for(const auto& face:faces)for(const auto p:face) {
    auto& v=vertices[{std::llround(p.x*1e7),std::llround(p.y*1e7)}];
    v.point=p;v.centers.push_back(center(face));
  }
  for(auto& [key,v]:vertices) {
    (void)key;if(v.centers.size()!=5)continue;
    std::ranges::sort(v.centers,[&](Point a,Point b) {
      return std::atan2(a.y-v.point.y,a.x-v.point.x)<std::atan2(b.y-v.point.y,b.x-v.point.x);
    });
    // The pentagons around each lattice vertex alternate their long-axis direction.
    const auto pattern=static_cast<std::int64_t>(std::floor(v.point.x)+2*std::floor(v.point.y));
    mesh.add(std::move(v.centers),pattern);
  }
}
}

void periodic(Mesh& mesh,const PatternGridIntent& g,Rect r) {
  if(g.mode==PatternGridMode::brick) {brick(mesh,g,r);return;}
  if(g.mode==PatternGridMode::snub_square||g.mode==PatternGridMode::cairo) {
    snub(mesh,r,g.mode==PatternGridMode::cairo);return;
  }
  if(g.mode==PatternGridMode::hexagonal||g.mode==PatternGridMode::kite) {
    const int half_window=g.mode==PatternGridMode::kite?36:63;
    const auto xs=range(r.x,r.x+r.width,1.5,half_window),ys=range(r.y,r.y+r.height,root3,half_window);
    for(int j=ys.first;j<=ys.last;++j)for(int i=xs.first;i<=xs.last;++i) {
      const Point c{1.5*i,root3*(j+0.5*((i%2+2)%2))};
      auto hex=regular(c,1,6);
      const int lattice=i-j+(i-((i%2+2)%2))/2;
      if(g.mode==PatternGridMode::hexagonal)mesh.add(std::move(hex),lattice);
      else for(int k=0;k<6;++k)
        mesh.add({c,midpoint(hex[(k+5)%6],hex[k]),hex[k],midpoint(hex[k],hex[(k+1)%6])},
            lattice+k,0,k*pi/3);
    }
    return;
  }
  if(g.mode==PatternGridMode::trihexagonal) {
    const auto xs=range(r.x,r.x+r.width,2,51),ys=range(r.y,r.y+r.height,root3,51);
    for(int j=ys.first;j<=ys.last;++j)for(int i=xs.first;i<=xs.last;++i) {
      const Point c{2.0*i+((j%2+2)%2),root3*j};
      auto hex=regular(c,1,6);mesh.add(hex,0,0);
      // Hexagon centers form a triangular lattice; its two faces contain
      // precisely the two equilateral interstitial triangles per hexagon.
      mesh.add({hex[0],hex[1],add(c,{1.5,root3/2})},1,1);
      mesh.add({hex[0],hex[5],add(c,{1.5,-root3/2})},2,1);
    }
    return;
  }
  if(g.mode==PatternGridMode::octagonal) {
    const auto xs=range(r.x,r.x+r.width,1),ys=range(r.y,r.y+r.height,1);
    const double t=g.truncation;
    for(int j=ys.first;j<=ys.last;++j)for(int i=xs.first;i<=xs.last;++i) {
      mesh.add({{i+t,double(j)},{i+1-t,double(j)},{double(i+1),j+t},{double(i+1),j+1-t},
          {i+1-t,double(j+1)},{i+t,double(j+1)},{double(i),j+1-t},{double(i),j+t}},0,0);
      mesh.add({{i-t,double(j)},{double(i),j-t},{i+t,double(j)},{double(i),j+t}},
          1+((i+j)%2+2)%2,1);
    }
    return;
  }
  const bool diamond=g.mode==PatternGridMode::diamond;
  const double angle=g.angle*pi/180;
  const Point a=diamond?rotate({1,0},-angle/2):Point{1,0};
  const Point b=rotate(a,angle);
  const double det=a.x*b.y-a.y*b.x;
  double min_u=1e100,max_u=-1e100,min_v=1e100,max_v=-1e100;
  const double orientation=g.mode==PatternGridMode::isometric?pi/6:0;
  for(auto p:rectangle(r.x,r.y,r.width,r.height)) {
    p=rotate(p,-orientation);
    const double u=(p.x*b.y-p.y*b.x)/det,v=(a.x*p.y-a.y*p.x)/det;
    min_u=std::min(min_u,u);max_u=std::max(max_u,u);min_v=std::min(min_v,v);max_v=std::max(max_v,v);
  }
  const auto xs=range(min_u,max_u,1),ys=range(min_v,max_v,1);
  for(int j=ys.first;j<=ys.last;++j)for(int i=xs.first;i<=xs.last;++i) {
    const Point p=add(mul(a,i),mul(b,j));
    Polygon cell{p,add(p,a),add(add(p,a),b),add(p,b)};
    for(auto& q:cell)q=rotate(q,orientation);
    if(g.mode==PatternGridMode::triangular||g.mode==PatternGridMode::isometric) {
      mesh.add({cell[0],cell[1],cell[3]},i+2*j);mesh.add({cell[1],cell[2],cell[3]},i+2*j+1);
    }else mesh.add(std::move(cell),i+j);
  }
}
} // namespace vecto::core::pattern_grid_detail
