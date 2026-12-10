#include "layer_render_state.hpp"
#include <algorithm>
namespace vecto::solid {
LayerRenderState& LayerRenderStates::film(const RenderFilmKey& key) {return films_[key];}
void LayerRenderStates::release(const RenderFilmKey& key) {films_.erase(key);}
void LayerRenderStates::retire(const RenderSceneKey& key) {
  std::erase_if(films_,[&](const auto& value) {return value.first.scene==key;});
}
}
