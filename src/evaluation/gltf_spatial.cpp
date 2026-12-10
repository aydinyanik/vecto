#include "vecto/core/gltf_spatial.hpp"
#include <algorithm>
namespace vecto::core {
SpatialMatrix gltf_source_to_spatial() {
  const double units=length_to_pixels(100,LengthUnit::centimeters);
  return SpatialMatrix{{units,0,0,0,0,-units,0,0,0,0,-units,0,0,0,0,1}};
}
bool gltf_scene_node(const GltfFrame& frame,std::size_t node) {
  const auto& roots=frame.source->scenes.at(std::size_t(frame.settings.scene)).roots;
  for(auto current=std::optional{node};current;current=frame.source->nodes.at(*current).parent)
    if(std::ranges::find(roots,*current)!=roots.end())return true;
  return false;
}
SpatialMatrix gltf_node_placement(const GltfFrame& frame,std::size_t node) {
  return compose(gltf_source_to_spatial(),SpatialMatrix{frame.pose->world.at(node)});
}
}
