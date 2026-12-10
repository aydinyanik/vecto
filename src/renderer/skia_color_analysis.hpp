#pragma once
#include "skia_histogram.hpp"
namespace vecto::renderer {
void reduce_color_analysis(SkCanvas&,const sk_sp<SkImage>&,const application::HistogramWork&,
    core::Rect,double,const core::AffineTransform&,SceneDrawMetrics&);
}
