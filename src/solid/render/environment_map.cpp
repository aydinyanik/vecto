#include "environment_map.hpp"
#include "color.hpp"
#include "vecto/image_io/image_io.hpp"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <numbers>

namespace vecto::solid {
namespace {
void prepare_map(EnvironmentMap& map) {
  if (!map.width || map.width>4096 || map.width!=2*map.height || map.pixels.size()!=std::size_t(map.width)*map.height)
    throw std::runtime_error("Environment must be a 2:1 lat-long image, at most 4096 x 2048");
  double sum=0;
  const auto count=unsigned(map.pixels.size());
  map.sampling.assign(count,{});
  std::vector<double> weights(count);
  std::vector<double> row_areas(map.height);
  for (unsigned y=0;y<map.height;++y)
    row_areas[y]=std::cos(double(y)*std::numbers::pi/map.height)-std::cos(double(y+1)*std::numbers::pi/map.height);
  const auto weight=[&](std::size_t index) {
    const auto rgb=map.pixels[index];
    for (const float value:{rgb.x,rgb.y,rgb.z})
      if (!std::isfinite(value) || value < -1e-6f) throw std::runtime_error("Environment radiance must be finite and nonnegative");
    // Sum of channels is positive in either working space and needs no Rec.709 assumption.
    return std::max(0.0,double(rgb.x)+rgb.y+rgb.z)*row_areas[index/map.width];
  };
  for (unsigned i=0;i<count;++i) sum+=(weights[i]=weight(i));
  // Keep support even in dark texels neighbouring bilinearly filtered emitters.
  // Unlike subtracting adjacent float CDF values, tiny masses remain representable.
  constexpr double support=1e-4;
  std::vector<unsigned> pending(count);
  std::size_t small=0,large=count;
  for (unsigned i=0;i<count;++i) {
    weights[i]=sum>0 ? (1-support)*weights[i]/sum*count+support : 1;
    map.sampling[i].alternate=i;
    if (weights[i]<1) pending[small++]=i;else pending[--large]=i;
  }
  while (small && large<count) {
    const auto low=pending[--small],high=pending[large++];
    // Sobol float samples have 24 fractional bits. Store the discrete split so the
    // PDF below matches sampling even for very small HDR probabilities.
    map.sampling[low].threshold=float(std::ceil(weights[low]*16777216.0)/16777216.0);
    map.sampling[low].alternate=high;
    weights[high]-=1-weights[low];
    if (weights[high]<1) pending[small++]=high;else pending[--large]=high;
  }
  // Derive the PDF from the stored thresholds, not the pre-quantized weights.
  // Each column splits exactly one/count mass between itself and its alternate.
  std::fill(weights.begin(),weights.end(),0);
  for (unsigned i=0;i<count;++i) {
    const auto& entry=map.sampling[i];
    weights[i]+=double(entry.threshold)/count;
    weights[entry.alternate]+=(1-double(entry.threshold))/count;
  }
  for (unsigned i=0;i<count;++i) {
    const auto area=(2*std::numbers::pi/map.width)*row_areas[i/map.width];
    map.sampling[i].pdf=float(weights[i]/area);
  }
}
}
std::shared_ptr<const EnvironmentMap> decode_environment(std::span<const std::uint8_t> bytes, std::string_view name,
    core::RenderingSpace space, std::stop_token stop) {
  const auto decoded=image_io::decode(bytes,image_io::InputSpace::assign_linear_srgb,
      {.working_bytes=256*1024*1024,.dimension=4096},stop,name);
  if (decoded.metadata.format!="openexr" && decoded.metadata.format!="hdr")
    throw std::runtime_error("Environment maps require Radiance HDR or OpenEXR");
  auto map=std::make_shared<EnvironmentMap>();
  map->width=decoded.metadata.width; map->height=decoded.metadata.height;
  map->pixels.reserve(decoded.pixels.size());
  const auto matrix=color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(space));
  for (const auto& pixel:decoded.pixels) {
    // Environment maps describe radiance, not cutout coverage. Undo association.
    if (pixel[3]<=0) map->pixels.push_back({});
    else map->pixels.push_back(convert_rgb({pixel[0]/pixel[3],pixel[1]/pixel[3],pixel[2]/pixel[3]},matrix));
  }
  prepare_map(*map);
  return map;
}
std::shared_ptr<const EnvironmentMap> load_environment(const std::filesystem::path& path, core::RenderingSpace space,
    std::stop_token stop) {
  std::ifstream file(path,std::ios::binary);
  if (!file) throw std::runtime_error("Cannot read environment map: "+path.string());
  const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)),{});
  return decode_environment(bytes,path.filename().string(),space,stop);
}
std::shared_ptr<const EnvironmentMap> convert_environment(const EnvironmentMap& source,color::RgbMatrix matrix) {
  auto map=std::make_shared<EnvironmentMap>();
  map->width=source.width;map->height=source.height;map->pixels.reserve(source.pixels.size());
  for (const auto pixel:source.pixels) map->pixels.push_back(convert_rgb(pixel,matrix));
  prepare_map(*map);
  return map;
}
}
