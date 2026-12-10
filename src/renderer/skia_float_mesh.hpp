#pragma once
#include "include/core/SkColor.h"
#include "include/core/SkPoint.h"
#include <span>
class SkCanvas;
class SkPaint;
namespace vecto::renderer::detail {
void warm_float_mesh();
bool draw_float_triangles(SkCanvas&, std::span<const SkPoint>,
                          std::span<const SkColor4f>, const SkPaint&);
}
