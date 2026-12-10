// Hat substitution adapted from https://github.com/isohedral/hatviz
// Copyright (c) 2023, Craig S. Kaplan. BSD 3-Clause License:
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
// 1. Redistributions of source code must retain the above copyright notice,
//    this list of conditions and the following disclaimer.
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
// 3. Neither the name of the copyright holder nor the names of its contributors
//    may be used to endorse or promote products derived from this software
//    without specific prior written permission.
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
// POSSIBILITY OF SUCH DAMAGE.

#include "pattern_grid_geometry.hpp"
#include "vecto/core/pattern_grid.hpp"
#include <algorithm>
#include <memory>

namespace vecto::core::pattern_grid_detail {
namespace {
constexpr double h3=root3/2;
using Matrix=std::array<double,6>;
constexpr Matrix identity{1,0,0,0,1,0};
Point apply(Matrix m,Point p) { return {m[0]*p.x+m[1]*p.y+m[2],m[3]*p.x+m[4]*p.y+m[5]}; }
Matrix compose(Matrix a,Matrix b) {
  return {a[0]*b[0]+a[1]*b[3],a[0]*b[1]+a[1]*b[4],a[0]*b[2]+a[1]*b[5]+a[2],
      a[3]*b[0]+a[4]*b[3],a[3]*b[1]+a[4]*b[4],a[3]*b[2]+a[4]*b[5]+a[5]};
}
Matrix match(Point a,Point b,Point c,Point d) {
  const auto u=sub(b,a),v=sub(d,c);const double length=u.x*u.x+u.y*u.y;
  const double co=(u.x*v.x+u.y*v.y)/length,si=(u.x*v.y-u.y*v.x)/length;
  return {co,-si,c.x-co*a.x+si*a.y,si,co,c.y-si*a.x-co*a.y};
}
Point intersect(Point a,Point b,Point c,Point d) {
  const auto u=sub(b,a),v=sub(d,c),w=sub(c,a);
  return add(a,mul(u,(w.x*v.y-w.y*v.x)/(u.x*v.y-u.y*v.x)));
}
const Polygon outline=[] {
  Polygon p{{0,0},{-1,-1},{0,-2},{2,-2},{2,-1},{4,-2},{5,-1},
      {4,0},{3,0},{2,2},{0,3},{0,2},{-1,2}};
  for(auto& q:p)q={q.x+.5*q.y,h3*q.y};
  return p;
}();
struct Tile;
using TilePtr=std::shared_ptr<Tile>;
struct Child { Matrix transform;TilePtr tile; };
struct Tile { Polygon shape;std::vector<Child> children;Rect bounds; };
using Tiles=std::array<TilePtr,4>; // H, T, P, F metatiles
Rect bounds(const Polygon& points) {
  double x=points.front().x,y=points.front().y,right=x,bottom=y;
  for(auto p:points) {x=std::min(x,p.x);y=std::min(y,p.y);right=std::max(right,p.x);bottom=std::max(bottom,p.y);}
  return {x,y,right-x,bottom-y};
}
Rect mapped_bounds(Matrix transform,Rect box) {
  auto points=rectangle(box.x,box.y,box.width,box.height);
  for(auto& p:points)p=apply(transform,p);
  return bounds(points);
}
void update_bounds(Tile& tile) {
  if(tile.children.empty()) {tile.bounds=bounds(tile.shape);return;}
  Polygon corners;
  for(const auto& child:tile.children) {
    const auto b=mapped_bounds(child.transform,child.tile->bounds);
    corners.push_back({b.x,b.y});corners.push_back({b.x+b.width,b.y+b.height});
  }
  tile.bounds=bounds(corners);
}
TilePtr make(Polygon shape) {
  auto result=std::make_shared<Tile>(Tile{std::move(shape),{}, {}});
  update_bounds(*result);return result;
}
Tiles initial() {
  auto leaf=make(outline);
  auto h=make({{0,0},{4,0},{4.5,h3},{2.5,5*h3},{1.5,5*h3},{-.5,h3}});
  h->children={{match(outline[5],outline[7],h->shape[5],h->shape[0]),leaf},
      {match(outline[9],outline[11],h->shape[1],h->shape[2]),leaf},
      {match(outline[5],outline[7],h->shape[3],h->shape[4]),leaf},
      {{-.25,h3*.5,2.5,h3*.5,.25,h3},leaf}};
  auto t=make({{0,0},{3,0},{1.5,3*h3}});
  t->children={{{.5,0,.5,0,.5,h3},leaf}};
  auto p=make({{0,0},{4,0},{3,2*h3},{-1,2*h3}});
  auto f=make({{0,0},{3,0},{3.5,h3},{3,2*h3},{-1,2*h3}});
  p->children={{{.5,0,1.5,0,.5,h3},leaf},{{.25,h3*.5,0,-h3*.5,.25,2*h3},leaf}};
  f->children=p->children;
  for(const auto& tile:{h,t,p,f})update_bounds(*tile);
  return {h,t,p,f};
}
std::vector<Child> patch(const Tiles& tiles) {
  // predecessor, edge, tile kind, matching edge; the two exceptional rules
  // match vertices belonging to two distinct predecessor metatiles.
  struct Rule { int previous,edge,type,match,other=-1,vertex=0; };
  constexpr std::array<Rule,28> rules{{
      {0,0,2,2},{1,0,0,2},{2,0,2,2},{3,0,0,2},{4,4,2,2},
      {0,4,3,3},{2,4,3,3},{4,1,3,0,3,2},{8,3,0,0},{9,2,2,0},
      {10,2,0,0},{11,4,2,2},{12,0,0,2},{13,0,3,3},{14,2,3,1},
      {15,3,0,4},{8,2,3,1},{17,3,0,0},{18,2,2,0},{19,2,0,2},
      {20,4,3,3},{20,0,2,2},{22,0,0,2},{23,4,3,3},{23,0,3,3},
      {16,0,2,2},{9,4,1,2,0,2},{4,0,3,3}}};
  std::vector<Child> result{{identity,tiles[0]}};
  for(const auto& r:rules) {
    const auto& old=result[r.previous];const auto& next=tiles[r.type];
    const Point q=apply(old.transform,old.tile->shape[r.edge]);
    const Point p=r.other<0?apply(old.transform,old.tile->shape[(r.edge+1)%old.tile->shape.size()]):
        apply(result[r.other].transform,result[r.other].tile->shape[r.vertex]);
    result.push_back({match(next->shape[r.match],next->shape[(r.match+1)%next->shape.size()],p,q),next});
  }return result;
}
Tiles substitute(const Tiles& tiles) {
  const auto children=patch(tiles);
  const auto point=[&](int n,int i) {return apply(children[n].transform,children[n].tile->shape[i]);};
  const auto b1=point(8,2),b2=point(21,2),rb=add(b1,rotate(sub(b2,b1),-2*pi/3));
  const auto p7=point(7,2),p25=point(25,2);
  const auto ll=intersect(b1,rb,point(6,2),p7);
  auto w=rotate(sub(point(6,2),ll),-pi/3);
  Polygon hp{ll,b1,add(b1,w),point(14,2)};
  w=rotate(w,-pi/3);hp.push_back(sub(hp[3],w));hp.push_back(point(6,2));
  const auto a=hp[2],b=add(hp[1],sub(hp[4],hp[5])),c=add(b,rotate(sub(a,b),-pi/3));
  Tiles result{make(hp),make({b,c,a}),make({p7,add(p7,sub(b1,ll)),b1,ll}),
      make({b2,point(24,2),point(25,0),p25,add(p25,sub(ll,b1))})};
  const std::array<std::vector<int>,4> selected{{{0,9,16,27,26,6,1,8,10,15},{11},{7,2,3,4,28},{21,20,22,23,24,25}}};
  for(int i=0;i<4;++i) {
    auto& tile=*result[i];for(int index:selected[i])tile.children.push_back(children[index]);
    const auto origin=center(tile.shape);for(auto& p:tile.shape)p=sub(p,origin);
    for(auto& child:tile.children) {child.transform[2]-=origin.x;child.transform[5]-=origin.y;}
    update_bounds(tile);
  }return result;
}
bool inside(Point p,const Polygon& polygon) {
  bool result=false;
  for(std::size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++) {
    const auto a=polygon[i],b=polygon[j];
    if((a.y>p.y)!=(b.y>p.y)&&p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)result=!result;
  }return result;
}
const std::vector<Polygon>& kite_cells() {
  static const auto result=[] {
    std::vector<Polygon> cells;
    // In these hat coordinates the underlying hexagon side is two units.
    // Taking complete kites by their centers recovers the eight hat atoms.
    for(int x=-3;x<=3;++x)for(int y=-3;y<=3;++y) {
      const Point c{3.0*x,root3*(2*y+((x%2+2)%2))};
      for(int k=0;k<6;++k) {
        const auto v=add(c,rotate({2,0},k*pi/3));
        Polygon kite{c,midpoint(add(c,rotate({2,0},(k-1)*pi/3)),v),v,
            midpoint(v,add(c,rotate({2,0},(k+1)*pi/3)))};
        if(inside(center(kite),outline))cells.push_back(std::move(kite));
      }
    }
    return cells;
  }();return result;
}
void emit(Mesh& mesh,const Child& child,const PatternGridIntent& g,Rect region) {
  if(mesh.cells.size()>=cell_budget)return;
  const auto box=mapped_bounds(child.transform,child.tile->bounds);
  if(box.x>region.x+region.width || box.y>region.y+region.height ||
      box.x+box.width<region.x || box.y+box.height<region.y)return;
  if(!child.tile->children.empty()) {
    for(const auto& c:child.tile->children)emit(mesh,{compose(child.transform,c.transform),c.tile},g,region);
    return;
  }
  const auto transformed=[&](Polygon p) {for(auto& v:p)v=apply(child.transform,v);return p;};
  const auto& m=child.transform;
  const auto reflected=m[0]*m[4]-m[1]*m[3]<0?1u:0u;
  const double angle=std::atan2(m[3],m[0]);
  const auto direction=static_cast<std::int64_t>(std::llround(angle*3/pi));
  const auto pattern=(direction%6+6)%6+2*reflected;
  if(g.hat_lines!=HatGridLines::kites)mesh.add(transformed(outline),pattern,reflected,angle);
  if(g.hat_lines!=HatGridLines::tiles) {
    std::uint32_t atom=0;
    for(const auto& cell:kite_cells()) {
      if(g.hat_lines==HatGridLines::kites)mesh.add(transformed(cell),pattern+atom,reflected);
      else {
        auto line=transformed(cell);line.push_back(line.front());
        mesh.cells.back().details.emplace_back(std::move(line),center(transformed(outline)));
      }
      ++atom;
    }
  }
}
}
void hat(Mesh& mesh,const PatternGridIntent& g,Rect region) {
  auto tiles=initial();for(std::uint32_t i=0;i<g.depth;++i)tiles=substitute(tiles);
  const auto origin=center(tiles[0]->shape);
  emit(mesh,{{1,0,-origin.x,0,1,-origin.y},tiles[0]},g,region);
}
} // namespace vecto::core::pattern_grid_detail
