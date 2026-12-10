#pragma once

#include "vecto/application/composition_proof.hpp"

class SkCanvas;

namespace vecto::renderer::windows {

void draw_composition_proof_scene(
    SkCanvas& canvas, vecto::application::PhysicalSize physical_size);

}  // namespace vecto::renderer::windows
