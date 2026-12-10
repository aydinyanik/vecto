#pragma once
#include "vecto/core/material_field_map.hpp"
#include "solid/render/render_budget.hpp"
#include "include/core/SkRefCnt.h"
#include <map>
#include <string>
class SkShader;
namespace vecto::solid { struct CanvasTexture; }
namespace vecto::renderer {
// Raw normalized U/V in RG, B=0, A=1; no working-space conversion or association.
sk_sp<SkShader> material_field_shader(const core::MaterialFieldMap&);
// Canvas-thread producer. Consumers retain immutable exports through GPU retirement.
class MaterialFieldBakeCache final {
 public:
  struct Stats { std::size_t hits{},misses{},retired{},resident_bytes{}; double bake_ms{}; };
  std::shared_ptr<const solid::CanvasTexture> get(std::shared_ptr<const core::MaterialFieldMap>,const char* renderer="filament-reference");
  void clear();
  Stats stats() const;
 private:
  struct Entry { std::weak_ptr<const core::MaterialFieldMap> source; std::weak_ptr<const solid::CanvasTexture> texture; };
  std::map<const core::MaterialFieldMap*,Entry> entries_;
  std::shared_ptr<solid::RenderBudget> budget_=std::make_shared<solid::RenderBudget>(32ULL<<20);
  Stats stats_;
  std::string renderer_;
  void trace(const char*) const;
};
}
