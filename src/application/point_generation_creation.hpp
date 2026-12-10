#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/cloner_intent.hpp"
namespace vecto::core {
inline void initialize_point_region(PointGenerationIntent& settings,const Document& document,
                                    const std::optional<Uuid>& selected) {
  settings.cloner_area_shape=ClonerAreaShape::rectangle;
  if(selected&&(document.find_path(*selected)||document.find_primitive(*selected))) {
    settings.cloner_area_shape=ClonerAreaShape::reference;
    settings.cloner_area_reference=selected;settings.cloner_path_reference=selected;
  }
}
}
