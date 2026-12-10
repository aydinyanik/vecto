#include "particles_3d_image_source.hpp"
#include "vecto/core/compact_image_pixels.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/half_float.hpp"
#include "vecto/core/paint_indexed.hpp"
#include "vecto/core/paint_layer.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <list>
#include <mutex>
#include <stdexcept>
#include <string>

namespace vecto::core {
namespace {
// A raster in its source's local frame: pixel (x, y) covers [left + x*step_x, +step_x) and
// [top + y*step_y, +step_y); `pixel` returns linear premultiplied RGBA (zero outside).
struct Grid final {
  std::int64_t x0{}, y0{}, width{}, height{};
  double left{}, top{}, step_x{1}, step_y{1};
};
// sRGB-encoded luminance of a linear premultiplied pixel, through a table so a large
// image costs no transcendental per pixel.
double encoded_luma(const std::array<float,4>& p) {
  static const auto table=[] {
    std::array<float,4097> t{};
    for(std::size_t i=0;i<t.size();++i) {
      const double v=double(i)/4096;
      t[i]=float(v<=.0031308?12.92*v:1.055*std::pow(v,1/2.4)-.055);
    }
    return t;
  }();
  if(!(p[3]>0))return 0;
  const double y=std::clamp((.2126*p[0]+.7152*p[1]+.0722*p[2])/p[3],0.,1.);
  return std::isfinite(y)?table[std::size_t(std::lround(y*4096))]:0;
}
double pixel_weight(const std::array<float,4>& p,Particle3DImageWeight weight) {
  const double alpha=std::isfinite(p[3])?std::clamp(double(p[3]),0.,1.):0;
  if(!(alpha>0))return 0;
  if(weight==Particle3DImageWeight::alpha)return alpha;
  const double luma=encoded_luma(p);
  return alpha*(weight==Particle3DImageWeight::luminance?luma:1-luma);
}
struct Cells final {
  std::int64_t factor{1}, columns{}, rows{};
  std::vector<std::array<double,5>> sums; // Premultiplied RGB, alpha and weight.
};
Cells make_cells(const Grid& grid) {
  Cells cells;
  // The smallest whole-pixel box that keeps the grid within the cell budget.
  while((grid.width+cells.factor-1)/cells.factor*((grid.height+cells.factor-1)/cells.factor)>std::int64_t(kParticleImageCells))
    ++cells.factor;
  cells.columns=(grid.width+cells.factor-1)/cells.factor;cells.rows=(grid.height+cells.factor-1)/cells.factor;
  cells.sums.assign(std::size_t(cells.columns*cells.rows),{});
  return cells;
}
void add(Cells& cells,const Grid& grid,std::int64_t x,std::int64_t y,const std::array<float,4>& p,Particle3DImageWeight weight) {
  const double w=pixel_weight(p,weight);if(!(w>0))return;
  auto& sum=cells.sums[std::size_t((y-grid.y0)/cells.factor*cells.columns+(x-grid.x0)/cells.factor)];
  for(unsigned c=0;c<4;++c)sum[c]+=std::isfinite(p[c])?double(p[c]):0.;
  sum[4]+=w;
}
std::shared_ptr<Particle3DShapeSource> build(const Grid& grid,const Cells& cells,std::uint64_t digest,std::size_t maximum_bytes) {
  struct Entry final { std::uint32_t cell; double weight; std::array<float,3> color; };
  std::vector<Entry> entries;double total{},cx{},cy{};
  const double area=double(cells.factor*cells.factor);
  const double cell_w=grid.step_x*double(grid.width)/double(cells.columns),cell_h=grid.step_y*double(grid.height)/double(cells.rows);
  for(std::size_t i=0;i<cells.sums.size();++i) {
    const auto& s=cells.sums[i];const double weight=s[4]/area;
    if(!(weight>1e-6) || !(s[3]>0))continue;
    const auto x=double(std::int64_t(i)%cells.columns)+.5,y=double(std::int64_t(i)/cells.columns)+.5;
    std::array<float,3> color{};
    for(unsigned c=0;c<3;++c)color[c]=float(std::clamp(s[c]/s[3],0.,65504.));
    entries.push_back({std::uint32_t(i),weight,color});total+=weight;
    cx+=weight*(grid.left+x*cell_w);cy+=weight*(grid.top+y*cell_h);
  }
  if(entries.empty() || !(total>0) || !std::isfinite(total))return nullptr;
  const auto words=kParticleImageHeaderWords+entries.size()*kParticleImageEntryWords;
  if(words*sizeof(std::uint32_t)>maximum_bytes)
    throw std::runtime_error("3D particle Image emission needs "+std::to_string(words*sizeof(std::uint32_t))+
        " bytes of birth table; the simulation input limit leaves "+std::to_string(maximum_bytes)+".");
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
  auto result=std::make_shared<Particle3DShapeSource>();result->digest=digest;
  auto& out=result->words;out.reserve(words);
  const auto put=[&](double value){out.push_back(std::bit_cast<std::uint32_t>(float(value)));};
  out.push_back(std::uint32_t(n));out.push_back(2U);
  put(grid.left);put(grid.top);put(cell_w);put(cell_h);out.push_back(std::uint32_t(cells.columns));
  put(cx/total);put(cy/total);out.push_back(0U);
  for(std::size_t i=0;i<n;++i) {
    const auto& e=entries[i];put(scaled[i]);out.push_back(alias[i]);out.push_back(e.cell);
    out.push_back(std::uint32_t(float_to_half(e.color[0]))|std::uint32_t(float_to_half(e.color[1]))<<16);
    out.push_back(std::uint32_t(float_to_half(e.color[2])));
  }
  return result;
}
// Tables retained across frame builds: an image by its content key, a paint layer by its
// tiles (held here, so tile identity cannot be reused while the entry lives).
struct Retained final {
  std::string key;
  Particle3DImageWeight weight{};
  PaintTileMap tiles;
  std::optional<PaintIndexedColor> indexed;
  double density{};
  std::shared_ptr<const Particle3DShapeSource> table;
  double width{}, height{};
};
struct Store final { std::mutex mutex; std::list<Retained> entries; };
Store& store() { static Store value; return value; }
constexpr std::size_t kRetainedTables=4;
} // namespace

std::shared_ptr<const Particle3DShapeSource> particle_3d_image_source(const Document& document,const Uuid& source,
    Particle3DImageWeight weight,const ImagePixelResolver& images,std::size_t maximum_bytes) {
  const auto* image=document.raster.find_image(source);
  const auto* paint=image?nullptr:document.raster.find_paint_layer(source);
  if((!image && !paint) || (image && image->video))return nullptr;
  const auto matches=[&](const Retained& entry) {
    if(entry.weight!=weight)return false;
    if(image)
      return entry.key==image_content_key(*image) &&
          entry.width==image->width && entry.height==image->height;
    return entry.key=="paint:"+source.text() && entry.density==paint->density && same_paint_tiles(entry.tiles,paint->tiles) &&
        entry.indexed==paint->indexed;
  };
  {
    auto& retained=store();std::lock_guard lock(retained.mutex);
    for(auto it=retained.entries.begin();it!=retained.entries.end();++it)if(matches(*it)) {
      retained.entries.splice(retained.entries.begin(),retained.entries,it);
      if(retained.entries.front().table && retained.entries.front().table->words.size()*sizeof(std::uint32_t)>maximum_bytes)
        throw std::runtime_error("3D particle Image emission needs more birth table than the simulation input limit leaves.");
      return retained.entries.front().table;
    }
  }
  Retained entry{image?image_content_key(*image):"paint:"+source.text(),weight,{},{},0,nullptr};
  ContentHasher hash;hash << std::string_view("image_source") << entry.key << std::uint32_t(weight);
  if(image) {
    entry.width=image->width;
    entry.height=image->height;
    hash << entry.width << entry.height;
  }
  std::shared_ptr<Particle3DShapeSource> table;
  if(image) {
    const auto pixels=images?images(*image):nullptr;
    if(!pixels || !has_cpu_pixels(*pixels) || !pixels->width || !pixels->height)
      throw std::runtime_error("Waiting for the pixels of this 3D particle emitter's Image source.");
    const auto* compact=compact_pixels(*pixels);
    Grid grid{0,0,pixels->width,pixels->height,-image->width/2,-image->height/2,
        image->width/double(pixels->width),image->height/double(pixels->height)};
    auto cells=make_cells(grid);
    for(std::int64_t y=0;y<grid.height;++y)for(std::int64_t x=0;x<grid.width;++x) {
      const auto index=std::size_t(y)*pixels->width+std::size_t(x);
      add(cells,grid,x,y,half_to_float_pixel(compact?compact->pixel(index):pixels->half_rgba[index]),weight);
    }
    table=build(grid,cells,hash.finish().low,maximum_bytes);
  } else {
    entry.tiles=paint->tiles;entry.indexed=paint->indexed;entry.density=paint->density;
    PaintTileMap resolved;if(paint->indexed)resolved=resolve_indexed_paint(*paint->indexed,paint->format);
    const auto& tiles=paint->indexed?resolved:paint->tiles;
    for(const auto& [key,tile]:tiles)hash << key.x << key.y << reinterpret_cast<std::uintptr_t>(tile.get());
    if(!tiles.empty() && paint->density>0) {
      std::int64_t tx0=tiles.begin()->first.x,tx1=tx0,ty0=tiles.begin()->first.y,ty1=ty0;
      for(const auto& [key,tile]:tiles){tx0=std::min<std::int64_t>(tx0,key.x);tx1=std::max<std::int64_t>(tx1,key.x);
        ty0=std::min<std::int64_t>(ty0,key.y);ty1=std::max<std::int64_t>(ty1,key.y);}
      const double step=1/paint->density;
      Grid grid{tx0*kPaintTileSize,ty0*kPaintTileSize,(tx1-tx0+1)*kPaintTileSize,(ty1-ty0+1)*kPaintTileSize,
          double(tx0*kPaintTileSize)*step,double(ty0*kPaintTileSize)*step,step,step};
      auto cells=make_cells(grid);
      for(const auto& [key,tile]:tiles) {
        if(!tile)continue;
        for(std::int64_t y=0;y<kPaintTileSize;++y)for(std::int64_t x=0;x<kPaintTileSize;++x)
          add(cells,grid,std::int64_t(key.x)*kPaintTileSize+x,std::int64_t(key.y)*kPaintTileSize+y,
              tile->pixel(std::size_t(y*kPaintTileSize+x)),weight);
      }
      table=build(grid,cells,hash.finish().low,maximum_bytes);
    }
  }
  entry.table=table;
  auto& retained=store();std::lock_guard lock(retained.mutex);
  retained.entries.push_front(std::move(entry));
  if(retained.entries.size()>kRetainedTables)retained.entries.pop_back();
  return table;
}
} // namespace vecto::core
