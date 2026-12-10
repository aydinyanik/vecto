#include "vecto_paint.hpp"
#include "gpu_resources.hpp"
#include "renderer/skia_scene_draw_internal.hpp"
#include "renderer/skia_render_caches.hpp"
#include "vecto/core/paint_layer.hpp"
#include "include/core/SkCanvas.h"
#include <cmath>
#include <cstdio>
namespace vecto::gltf_probe {
struct VectoPaint::State {
    core::DrawItem item;
    renderer::RenderCaches caches;
    uint64_t draws{}, uploads{}, last_uploads{};
};
VectoPaint::VectoPaint(bool scene) : state_(std::make_unique<State>()) {
    auto tile=std::make_shared<core::PaintTile>(core::PaintPixelFormat::rgba16f);
    for (int y=0;y<256;++y) for (int x=0;x<256;++x) {
        const float distance=std::hypot(float(x)-128,float(y)-107.5f);
        if (scene ? std::abs(distance-46)<3 : x<128)
            tile->set_pixel(size_t(y)*256+x,{0,.25f,.5f,.5f});
    }
    tile->stamp_revision(0,{0,0,255,255});
    auto raster=std::make_shared<core::PaintRaster>();
    raster->format=core::PaintPixelFormat::rgba16f;
    raster->tiles.emplace(core::PaintTileKey{0,0},std::move(tile));
    state_->item.paint_raster=std::move(raster);
}
VectoPaint::~VectoPaint() = default;
void VectoPaint::draw(SkCanvas& canvas, GrRecordingContext* context, uint32_t width) {
    auto& s=*state_;
    renderer::RenderCacheScope scope(s.caches,context);
    SkAutoCanvasRestore restore(&canvas,true);
    canvas.scale(float(width)/256,float(width)/256);
    renderer::SceneDrawMetrics metrics;
    require(renderer::detail::draw_paint_raster(canvas,s.item,metrics), "Vecto paint raster draw rejected");
    ++s.draws; s.last_uploads=metrics.image_uploads; s.uploads+=metrics.image_uploads;
}
void VectoPaint::edit() {
    auto& s=*state_;
    auto raster=std::make_shared<core::PaintRaster>(*s.item.paint_raster);
    const auto old=raster->tiles.at({0,0});
    auto changed=std::make_shared<core::PaintTile>(*old);
    for (int y=110;y<117;++y) for (int x=85;x<171;++x)
        changed->set_pixel(size_t(y)*256+x,{.5f,0,0,.5f});
    changed->stamp_revision(old->revision().id,{85,110,170,116});
    raster->tiles[{0,0}]=std::move(changed);
    s.item.paint_raster=std::move(raster);
}
void VectoPaint::verify_cache() const {
    const auto& s=*state_;
    require(s.draws>1 && s.uploads>0 && s.last_uploads==0, "Vecto paint tile cache did not settle");
    std::printf("Vecto paint cache verified: draws=%llu uploads=%llu last_uploads=%llu\n",
        static_cast<unsigned long long>(s.draws),static_cast<unsigned long long>(s.uploads),
        static_cast<unsigned long long>(s.last_uploads));
}
}
