#include "skia_cryptomatte.hpp"

#include "skia_render_caches.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/cryptomatte.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTileMode.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"

#include <algorithm>
#include <bit>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace vecto::renderer::detail {
namespace {

// Rank textures of the layers drawn most recently; a layer's ranks upload once.
struct ResidentRanks final {
  std::weak_ptr<const core::CryptomatteData> data;
  const void* context{};
  std::vector<sk_sp<SkImage>> ranks;
  std::uint64_t used{};
};
struct CryptomatteRankCache final {
  std::vector<ResidentRanks> entries;
  std::uint64_t clock{};
};
constexpr std::size_t kResidentLayers = 4;

// Each rank is RGBA8: index low and high bytes, coverage low and high bytes (the packed
// 32-bit entry in little-endian order). Exact under half precision: every channel holds an
// integer up to 255.
sk_sp<SkImage> rank_raster(const std::shared_ptr<const core::CryptomatteData>& data, std::size_t rank) {
  const auto info = SkImageInfo::Make(int(data->width), int(data->height), kRGBA_8888_SkColorType,
                                      kUnpremul_SkAlphaType);
  const auto& entries = data->ranks[rank];
  if constexpr (std::endian::native != std::endian::little) {
    std::vector<std::uint8_t> bytes(entries.size() * 4);
    for (std::size_t n = 0; n < entries.size(); ++n)
      for (std::size_t b = 0; b < 4; ++b) bytes[n * 4 + b] = std::uint8_t(entries[n] >> (8 * b));
    return SkImages::RasterFromData(info, SkData::MakeWithCopy(bytes.data(), bytes.size()), info.minRowBytes());
  }
  auto* owner = new std::shared_ptr<const core::CryptomatteData>(data);
  auto bytes = SkData::MakeWithProc(entries.data(), entries.size() * sizeof(std::uint32_t),
      [](const void*, void* context) { delete static_cast<std::shared_ptr<const core::CryptomatteData>*>(context); },
      owner);
  return SkImages::RasterFromData(info, std::move(bytes), info.minRowBytes());
}

const std::vector<sk_sp<SkImage>>* resident_ranks(GrDirectContext* direct,
                                                  const std::shared_ptr<const core::CryptomatteData>& data,
                                                  SceneDrawMetrics& metrics) {
  auto& cache = render_caches().get<CryptomatteRankCache>();
  std::erase_if(cache.entries, [](const ResidentRanks& entry) { return entry.data.expired(); });
  ++cache.clock;
  for (auto& entry : cache.entries)
    if (entry.context == direct && entry.data.lock() == data) {
      entry.used = cache.clock;
      return &entry.ranks;
    }
  ResidentRanks entry{data, direct, {}, cache.clock};
  for (std::size_t rank = 0; rank < data->ranks.size(); ++rank) {
    auto texture = SkImages::TextureFromImage(direct, rank_raster(data, rank), skgpu::Mipmapped::kNo,
                                              skgpu::Budgeted::kNo);
    if (!texture) return nullptr;
    entry.ranks.push_back(std::move(texture));
    ++metrics.image_uploads;
    metrics.image_upload_bytes += data->ranks[rank].size() * sizeof(std::uint32_t);
  }
  if (cache.entries.size() >= kResidentLayers)
    cache.entries.erase(std::ranges::min_element(cache.entries, {}, &ResidentRanks::used));
  cache.entries.push_back(std::move(entry));
  return &cache.entries.back().ranks;
}

// One effect per rank count: sum over ranks of lut[index] * coverage.
sk_sp<SkRuntimeEffect> matte_effect(std::size_t ranks) {
  static std::mutex mutex;
  static std::map<std::size_t, sk_sp<SkRuntimeEffect>> effects;
  const std::lock_guard lock(mutex);
  if (const auto found = effects.find(ranks); found != effects.end()) return found->second;
  std::string source = "uniform shader lut;\nuniform float lutWidth;\n";
  for (std::size_t rank = 0; rank < ranks; ++rank) source += "uniform shader rank" + std::to_string(rank) + ";\n";
  source += R"(
    half4 contribution(half4 v) {
      float slot = floor(float(v.r) * 255.0 + 0.5) + floor(float(v.g) * 255.0 + 0.5) * 256.0;
      float coverage = (floor(float(v.b) * 255.0 + 0.5) + floor(float(v.a) * 255.0 + 0.5) * 256.0) / 65535.0;
      float row = floor(slot / lutWidth);
      float column = slot - row * lutWidth;
      return lut.eval(float2(column + 0.5, row + 0.5)) * half(coverage);
    }
    half4 main(float2 p) {
      half4 sum = half4(0);
  )";
  for (std::size_t rank = 0; rank < ranks; ++rank)
    source += "      sum += contribution(rank" + std::to_string(rank) + ".eval(p));\n";
  source += "      return half4(sum.rgb, min(sum.a, 1.0));\n    }\n";
  auto effect = SkRuntimeEffect::MakeForShader(SkString(source.c_str())).effect;
  effects.emplace(ranks, effect);
  return effect;
}

}  // namespace

sk_sp<SkImage> cryptomatte_texture(SkCanvas& canvas, const core::CryptomatteImage& image, SceneDrawMetrics& metrics) {
  auto* direct = GrAsDirectContext(canvas.recordingContext());
  const auto& data = image.data();
  if (!direct || !data || !data->width || !data->height) return {};
  const int width = int(data->width), height = int(data->height);
  auto target = SkSurfaces::RenderTarget(direct, skgpu::Budgeted::kNo, working_info(width, height), 0,
                                         kTopLeft_GrSurfaceOrigin, nullptr, true);
  if (!target) return {};
  if (data->ranks.empty()) {
    target->getCanvas()->clear(SK_ColorTRANSPARENT);
    return target->makeImageSnapshot();
  }
  const auto* ranks = resident_ranks(direct, data, metrics);
  const auto effect = matte_effect(data->ranks.size());
  if (!ranks || !effect) return {};
  // The table is a power of two wide, so the shader's row division is exact.
  const auto& lut = image.lut();
  const auto table_width = std::min<std::size_t>(4096, std::bit_ceil(std::max<std::size_t>(lut.size(), 1)));
  const auto table_height = (lut.size() + table_width - 1) / table_width;
  std::vector<core::HalfPixel> table(table_width * table_height, core::HalfPixel{});
  std::ranges::copy(lut, table.begin());
  const auto table_info = SkImageInfo::Make(int(table_width), int(table_height), kRGBA_F16_SkColorType,
                                            kUnpremul_SkAlphaType);
  const auto table_image = SkImages::RasterFromData(table_info,
      SkData::MakeWithCopy(table.data(), table.size() * sizeof(core::HalfPixel)), table_info.minRowBytes());
  if (!table_image) return {};
  const SkSamplingOptions nearest(SkFilterMode::kNearest);
  SkRuntimeShaderBuilder builder(effect);
  builder.child("lut") = table_image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest);
  builder.uniform("lutWidth") = float(table_width);
  for (std::size_t rank = 0; rank < ranks->size(); ++rank)
    builder.child(("rank" + std::to_string(rank)).c_str()) =
        (*ranks)[rank]->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, nearest);
  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlendMode(SkBlendMode::kSrc);
  target->getCanvas()->drawPaint(paint);
  ++metrics.effect_stages;
  return target->makeImageSnapshot();
}

}  // namespace vecto::renderer::detail
