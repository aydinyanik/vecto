#pragma once
#include "vecto/platform/environment.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/paint_layer.hpp"
#include "vecto/core/paint_liquify.hpp"
#include "vecto/core/paint_texture.hpp"
#include "vecto/core/paint_tip.hpp"
#include "vecto/core/pixel_selection.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// TEMPORARY first-stroke trace (VECTO_PAINT_TRACE=1): stderr lines stamped in ms since first use.
inline bool paint_trace_on() {
  static const bool on = [] {
#if defined(_WIN32)
    std::size_t size{};
    return getenv_s(&size, nullptr, 0, "VECTO_PAINT_TRACE") == 0 && size > 0;
#else
    return vecto::platform::environment_set("VECTO_PAINT_TRACE");
#endif
  }();
  return on;
}
inline double paint_trace_ms() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}
inline double paint_trace_since(std::chrono::steady_clock::time_point at) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - at).count();
}
#define VECTO_PAINT_TRACE(...) do { if (::vecto::core::paint_trace_on()) { \
  std::fprintf(stderr, "[paint %9.1f] ", ::vecto::core::paint_trace_ms()); std::fprintf(stderr, __VA_ARGS__); \
  std::fputc('\n', stderr); std::fflush(stderr); } } while (0)

// GPU execution of wet-mixing dabs (Paint mode with Mix with canvas paint), as a
// renderer adapter. The stroke keeps dab geometry, coverage, the mixing state's
// scalars; the GPU keeps the working pixels of every tile it has read, the
// carried paint and the spectral pigment passes, and when the stroke publishes
// it encodes the changed pixels as the layer stores them and reads those back.
// Tiles are 16-bit linear premultiplied RGBA, as the stroke's working copy; the
// GPU holds them as half floats (11 significant bits, eight times finer than
// 8-bit layers).
struct PaintMixGpuSettings final {
  PaintPixel source{};  // premultiplied fresh ink at full coverage
  float strength{1};    // stroke opacity
  PaintPixelFormat format{PaintPixelFormat::rgba8};  // the layer's pixels, as publication reads them
  bool smudge{};        // Smudge mode: moves the canvas along with the brush, no ink or mixing
  // Liquify mode: dabs add to the session's displacement field and publication
  // resamples its origin through it, once per batch rather than once per dab.
  std::shared_ptr<PaintLiquifySession> liquify;
  PaintLiquifyTool liquify_tool{PaintLiquifyTool::forward_warp};
  bool liquify_reverse{};
  bool dull{};          // carry one averaged color instead of an image
  float softening{};    // carried paint blends toward its average
  // Sample All Layers: the layer is seen over the backdrop and solved back.
  bool backdrop{};
  float layer_opacity{1};
  BlendMode layer_blend{BlendMode::normal};
  BlendModeSpace layer_blend_space{BlendModeSpace::perceptual};
  // The stroke's selection, frozen; empty for none. Coverage the GPU rasterizes
  // itself is masked by it there.
  PixelMask selection;
  // Protect Alpha: every write keeps the pixel's alpha and only rescales the
  // new color to it, so the GPU's pixels and the canvas never show other alpha.
  bool protect_alpha{};
  // The canvas may show the stroke from the GPU (see PaintMixGpuStroke::show).
  bool display{};
};

// A tip texture layer of a dab the GPU rasterizes (render_once's tip_texture):
// its source at a mip level, with texture coordinates affine in the unit-disc
// position, s = s[0] u + s[1] v + s[2] and t likewise, in texture units.
struct PaintMixGpuTexture final {
  std::shared_ptr<const PaintTextureSource> source, aux;  // aux: crayon's paper drift
  int level{};
  std::array<double, 3> s{}, t{};
  BrushTexture kind{BrushTexture::grain};
  bool image{}, invert{}, deposition{};
  BrushMaskBlend blend{BrushMaskBlend::multiply};
  float opacity{1}, brightness{}, contrast{}, strength{}, deposition_softness{};
  float height{};  // Height blend amount (brush_grain_height)
};

// One dab's coverage for the GPU to rasterize instead of the CPU kernel: the
// inputs of PaintLayerStroke::render_once, which it reproduces per pixel.
struct PaintMixGpuShape final {
  std::shared_ptr<const PaintTipShape> tip;  // null: the analytic round tip
  std::array<double, 2> center{};            // dab center, layer pixels
  std::array<float, 4> inverse{};            // inverse axes: pixel offsets to the unit disc
  std::array<float, 4> box{};                // tips: the unit-space box the kernel visits
  std::array<float, 3> quadratic{};          // squared unit radius: a dx^2 + 2 b dx dy + c dy^2
  float radius{1}, hardness{1}, flow{1}, ceiling{};
  float falloff_steps{1024};                 // paint_falloff_steps(radius)
  bool shaped{}, aliased{}, textured{};
  std::optional<std::array<float, 8>> rings;
  float isotropic_scale{}, depth{1}, soft{1}, texels{}, texel_origin{};
  int image_level{-1};  // image tips: the mip level the kernel samples
  std::array<float, 2> image_scale{};
  std::array<float, 3> shading{};
  float pressure{.55F};
  std::vector<PaintMixGpuTexture> textures;
};

struct PaintMixGpuDab final {
  std::array<std::int64_t, 4> rect{};  // inclusive layer pixels around the dab
  // Per rect pixel, row-major, as IEEE half RGBA: the dab's coverage mask, that
  // coverage inside the selection, 0, 0. Empty when `shape` is set: the GPU
  // rasterizes the coverage itself.
  std::vector<std::uint16_t> coverage;
  std::optional<PaintMixGpuShape> shape;
  std::array<std::int64_t, 2> shift{};  // carried paint's offset since the previous dab
  bool picked_up{};                      // the brush holds paint from earlier dabs
  bool continuing{};                     // a previous dab exists (deposition follows travel)
  float step{.5F};                       // travel since the previous dab, in diameters
  float fresh{}, pickup{};               // fresh ink share and canvas pickup per dab
  float blur_sigma{};                    // Mix Blur gaussian sigma (layer pixels); 0 for none
  // Liquify: the dab's center and unit-disc axes (PaintDab) and its travel since
  // the previous dab, in layer pixels.
  std::array<double, 2> center{};
  std::array<double, 4> axes{1, 0, 0, 1};
  std::array<double, 2> travel{};
};

// Tip texture layers a dab the GPU rasterizes may have.
inline constexpr std::size_t kPaintMixGpuTextures = 4;

class PaintMixGpuStroke {
 public:
  virtual ~PaintMixGpuStroke() = default;
  // Whether dabs may carry a shape for the GPU to rasterize.
  [[nodiscard]] virtual bool rasterizes() const = 0;
  [[nodiscard]] virtual bool resident(PaintTileKey key) const = 0;
  // A tile made resident: its working pixels (null: transparent), the working
  // copy allocate() makes of its pre-stroke pixels (null: `working`), those
  // pre-stroke pixels as the layer stores them (null: transparent) and, with
  // Sample All Layers, its backdrop (null: nothing below).
  struct Upload { const std::uint16_t* working; const std::uint16_t* original; const PaintTile* before; const std::uint16_t* backdrop; };
  [[nodiscard]] virtual bool upload(PaintTileKey key, const Upload& tile) = 0;
  // Liquify: whether the session's textures hold a tile's origin pixels, and adding
  // tiles' pixels in one go (16-bit working pixels, null: transparent).
  struct Origin { PaintTileKey key; const std::uint16_t* working; };
  [[nodiscard]] virtual bool has_origin(PaintTileKey key) const = 0;
  [[nodiscard]] virtual bool upload_origins(std::span<const Origin> tiles) = 0;
  [[nodiscard]] virtual bool dab(const PaintMixGpuDab& dab) = 0;
  // Publication: tile-local inclusive rects of resident tiles, encoded into the
  // layer tiles as PaintTile::set_pixel does. Pixels whose working value is
  // still the original keep their pre-stroke bytes.
  struct Publish { PaintTileKey key; std::array<int, 4> rect; PaintTile* tile; };
  [[nodiscard]] virtual bool publish(std::span<const Publish> tiles) = 0;
  // Whether show() works: the canvas samples this GPU's textures (requested
  // with PaintMixGpuSettings::display). It then reads nothing back while the
  // stroke paints, only at its end.
  [[nodiscard]] virtual bool shows() const = 0;
  // Publication without readback: brings the displayable copy of the given
  // tile-local rects up to date and returns a handle per tile for its revision
  // (PaintTile::Revision::gpu). Empty while the canvas still reads every copy:
  // try again shortly.
  struct Show { PaintTileKey key; std::array<int, 4> rect; };
  [[nodiscard]] virtual std::vector<std::shared_ptr<const PaintTileGpuPixels>> show(std::span<const Show> tiles) = 0;
  // Tile-local inclusive rects of resident tiles, into full-tile working buffers.
  struct Read { PaintTileKey key; std::array<int, 4> rect; std::uint16_t* working; };
  [[nodiscard]] virtual bool read(std::span<const Read> reads) = 0;
};

class PaintMixGpu {
 public:
  virtual ~PaintMixGpu() = default;
  // Starts preparing the GPU in the background, if not yet begun, so that a
  // stroke which follows need not wait for it. Never waits.
  virtual void prepare() = 0;
  // Waits for a preparation in progress (call it off the UI thread). Null when
  // the GPU is unavailable; the stroke then mixes on the CPU.
  [[nodiscard]] virtual std::unique_ptr<PaintMixGpuStroke> begin(const PaintMixGpuSettings& settings) = 0;
};

}  // namespace vecto::core
