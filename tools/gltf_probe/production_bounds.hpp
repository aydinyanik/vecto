#pragma once
#include <memory>
namespace vecto::core {struct GltfFrame;}
class SkCanvas;
class GrDirectContext;
namespace vecto::gltf_probe {
void production_bounds(SkCanvas&,GrDirectContext&,std::shared_ptr<const core::GltfFrame>);
}
