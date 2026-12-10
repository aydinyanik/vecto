#pragma once
#include "include/core/SkRefCnt.h"
class SkImage; class SkShader; class SkSurface;
namespace vecto::core { struct EvaluatedEffect; struct Rect; }
namespace vecto::renderer { struct SceneDrawMetrics; namespace detail {
sk_sp<SkShader> vignette_shader(SkSurface&, const core::EvaluatedEffect&, core::Rect,
    double scale, const sk_sp<SkImage>&, SceneDrawMetrics&);
}}
