#pragma once
#include "vecto/core/material_field_map.hpp"
#include "vecto/core/surface_material.hpp"
#include "effect_field_map_cache.hpp"
#include <deque>
namespace vecto::core {
struct EvalContext;
class MaterialFieldMapCache final {
 public:
  std::shared_ptr<const MaterialFieldMap> sample(const EvalContext&,const Document&,const SurfaceMaterialTag&,Rect);
 private:
  EffectFieldMapCache cache_;
  Uuid document_;
  struct Entry {std::shared_ptr<const MaterialFieldMap> map; std::shared_ptr<const std::vector<float>> identity;};
  std::deque<Entry> entries_;
  std::size_t bytes_{};
};
}
