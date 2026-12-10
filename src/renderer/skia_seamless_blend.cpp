#include "skia_seamless_blend.hpp"
#include "skia_effect_parameter.hpp"
#include "skia_f16_sksl.hpp"
#include "skia_light_alpha_sksl.hpp"
#include "skia_scene_draw.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_effect.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// The solve runs on a grid one pixel larger than the stage on every side, so
// the ring outside the stage reaches the backdrop. Grid texel q covers stage
// raster pixel q - 1.
//
// Unknown: the correction x = f - s, where s is the artwork's encoded color
// (extended one pixel past its coverage, then filled smoothly over every other
// uncovered pixel) and f the blended result. Covered
// pixels solve sum_n (x_p - x_n) = b_p, where b is the guidance divergence
// minus the artwork's own Laplacian. Uncovered pixels over a known backdrop
// are pinned: x = target - s, so f equals the backdrop there. Uncovered
// pixels with nothing behind them (empty canvas, or outside the rendered
// view or export) are free unknowns with zero guidance, and the grid edge is
// a free (Neumann) edge, so an unseen boundary never pulls the result back to
// the artwork's own colors. Coarse levels solve for the error with zero
// boundaries on a cut-cell stencil (below). Each V-cycle preconditions one
// GCR step (seamless_blend_shader), so mattes the coarse grids under-resolve
// cannot make the solve diverge.
constexpr auto transfer_source = R"(
  float3 encodeTone(float3 v) {
    float3 a = abs(v);
    float3 e = mix(12.92 * a, 1.055 * pow(a, float3(1.0/2.4)) - 0.055, step(0.0031308, a));
    return sign(v) * e;
  }
  float3 decodeTone(float3 v) {
    float3 a = abs(v);
    float3 d = mix(a / 12.92, pow((a + 0.055) / 1.055, float3(2.4)), step(0.04045, a));
    return sign(v) * d;
  }
  const float kCovered = 0.002;
)";
// Encoded artwork color; uncovered pixels take the coverage-weighted mean of
// covered neighbors so edge gradients stay small. a marks known colors; the
// rest are filled (Solver::fill) so every uncovered pixel's correction is
// relative to a smooth extension of the artwork, never to black.
constexpr auto seed_source = R"(
  uniform shader inputImage;
  float3 tone(float4 c) { return encodeTone(c.rgb / c.a); }
  float4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    if (c.a > kCovered) return float4(tone(c), 1);
    float3 sum = float3(0); float weight = 0;
    for (float dy = -1; dy <= 1; dy += 1) for (float dx = -1; dx <= 1; dx += 1) {
      float4 n = float4(inputImage.eval(p + float2(dx, dy)));
      if (n.a > kCovered) { sum += n.a * tone(n); weight += n.a; }
    }
    return float4(weight > 0 ? sum / weight : float3(0), weight > 0 ? 1 : 0);
  }
)";
// The filled color with the coverage flag.
constexpr auto source_source = R"(
  uniform shader colors; uniform shader inputImage;
  float4 main(float2 p) {
    return float4(float4(colors.eval(p)).rgb, float4(inputImage.eval(p)).a > kCovered ? 1 : 0);
  }
)";
// Encoded backdrop, blended toward the artwork's own color by backdrop alpha;
// a is that alpha, and a backdrop under one half counts as unknown.
constexpr auto target_source = R"(
  uniform shader backdrop; uniform shader source;
  float4 main(float2 p) {
    float4 b = float4(backdrop.eval(p));
    float4 s = float4(source.eval(p));
    // Zero-alpha light behind counts by its light weight.
    float a = clamp(lightWeight(b), 0, 1);
    float3 behind = lightWeight(b, 0.00001) > 0.00001 ? encodeTone(lightStraight(b, 0.00001)) : s.rgb;
    return float4(mix(s.rgb, behind, a), a);
  }
)";
// Guidance per neighbor pair: the artwork's gradient (luminance only in Detail
// Only) scaled by Object Detail; Mix Textures swaps in the backdrop's gradient,
// scaled by Backdrop Texture, wherever it is stronger and known on both sides.
// Pairs with a free pixel carry no guidance either way, so the right-hand side
// stays balanced when no backdrop is known at all. a: 1 for unknowns (covered
// or free), 0 for pinned pixels.
constexpr auto rhs_source = R"(
  uniform shader source; uniform shader target; uniform shader objectDetail; uniform shader backdropTexture;
  uniform int mode;
  const float3 kLuma = float3(0.2126, 0.7152, 0.0722);
  float3 guide(float3 sp, float4 tp, float2 q, float gain, float textureGain) {
    float4 sq = float4(source.eval(q)), tq = float4(target.eval(q));
    if (sq.a < 0.5 && tq.a < 0.5) return float3(0);
    float3 own = sp - sq.rgb;
    float3 g = mode == 2 ? float3(dot(own, kLuma)) : own;
    g *= gain;
    if (mode == 1 && tp.a >= 0.5 && tq.a >= 0.5) {
      float3 behind = (tp.rgb - tq.rgb) * textureGain;
      if (dot(behind, behind) > dot(g, g)) g = behind;
    }
    return g - own;
  }
  float4 main(float2 p) {
    float4 s = float4(source.eval(p));
    float4 t = float4(target.eval(p));
    if (s.a < 0.5) return float4(0, 0, 0, t.a < 0.5 ? 1 : 0);
    float gain = max(0, float(objectDetail.eval(p).r));
    float k = max(0, float(backdropTexture.eval(p).r));
    float3 r = guide(s.rgb, t, p + float2(1, 0), gain, k) + guide(s.rgb, t, p - float2(1, 0), gain, k) +
        guide(s.rgb, t, p + float2(0, 1), gain, k) + guide(s.rgb, t, p - float2(0, 1), gain, k);
    return float4(r, 1);
  }
)";
// Pinned corrections, weighted 1 (pinned) or 0 (unknown) for the fill below.
constexpr auto init_source = R"(
  uniform shader source; uniform shader target;
  float4 main(float2 p) {
    float4 s = float4(source.eval(p));
    float4 t = float4(target.eval(p));
    bool pinned = s.a < 0.5 && t.a >= 0.5;
    return float4(pinned ? t.rgb - s.rgb : float3(0), pinned ? 1 : 0);
  }
)";
// b.a holds the unknown flag on the finest grid and the pinned fraction u on
// coarser grids ("uncovered" below means pinned; free pixels are unknowns).
// Links beyond the grid are absent (a free edge). levelScale is 4^level (grid
// spacing squared); halfCell is half a fine pixel in cells.
// Cut-cell stencil: a link to a pinned neighbor ends at a Dirichlet wall at
// distance 1 - (u_p + u_n) / 2 (plus half a fine pixel), so coarse cells see
// the boundary where the fine grid has it; a partially pinned cell's walls are
// at least as strong as one at 1/2 - u_p. On the finest grid this is the
// ordinary 5-point Laplacian with Dirichlet neighbors.
constexpr auto level_source = R"(
  uniform shader x; uniform shader b;
  uniform float levelScale; uniform float halfCell; uniform float2 gridSize; uniform int finest;
  bool inGrid(float2 q) { return q.x > 0 && q.y > 0 && q.x < gridSize.x && q.y < gridSize.y; }
  float uncovered(float2 q) {
    float a = float4(b.eval(q)).a;
    return finest != 0 ? 1 - a : a;
  }
  bool active(float u) { return u < 0.5; }
  // rgb: weighted neighbor sum; a: diagonal.
  float4 stencil(float2 p, float up) {
    float3 sum = float3(0);
    float diagonal = 0, walls = 0;
    for (int k = 0; k < 4; ++k) {
      float2 d = k == 0 ? float2(1, 0) : k == 1 ? float2(-1, 0) : k == 2 ? float2(0, 1) : float2(0, -1);
      if (!inGrid(p + d)) continue;
      float un = uncovered(p + d);
      float3 xn = float4(x.eval(p + d)).rgb;
      float g = active(un) ? 1 : 1 / max(1 - 0.5 * (up + un) + halfCell * un, 0.05);
      sum += g * xn; diagonal += g;
      if (!active(un)) walls += g;
    }
    if (up > 0) diagonal += max(0, 1 / (0.5 - up) - walls);
    return float4(sum, diagonal);
  }
)";
constexpr auto smooth_source = R"(
  float4 main(float2 p) {
    float3 xp = float4(x.eval(p)).rgb;
    float u = uncovered(p);
    if (!active(u)) return float4(xp, 1);
    float4 s = stencil(p, u);
    float3 jacobi = (s.rgb + levelScale * float4(b.eval(p)).rgb) / s.a;
    return float4(mix(xp, jacobi, 0.8), 1);
  }
)";
// Evaluated on the coarse grid with the fine level bound: the residual of the
// four fine children, averaged, with their averaged pinned fraction. A child
// beyond an odd-sized grid has no residual and takes the pinned flag of the
// nearest ring pixel on the finest grid (`ring`, `ringScale` = 2^level), so a
// coarse edge cell is pinned where the ring is and free where it is free.
constexpr auto restrict_source = R"(
  uniform shader ring; uniform float ringScale; uniform float2 ringSize;
  float4 residual(float2 q) {
    float u = uncovered(q);
    if (!active(u)) return float4(0, 0, 0, u);
    float4 s = stencil(q, u);
    return float4(float4(b.eval(q)).rgb - (s.a * float4(x.eval(q)).rgb - s.rgb) / levelScale, u);
  }
  float4 main(float2 c) {
    float4 sum = float4(0);
    for (int k = 0; k < 4; ++k) {
      float2 q = 2 * c + float2(k == 0 || k == 2 ? -0.5 : 0.5, k < 2 ? -0.5 : 0.5);
      if (inGrid(q)) sum += residual(q);
      else sum.a += 1 - float4(ring.eval(clamp(q * ringScale, float2(0.5), ringSize - 0.5))).a;
    }
    return 0.25 * sum;
  }
)";
constexpr auto correct_source = R"(
  uniform shader coarse;
  float4 main(float2 p) {
    float3 xp = float4(x.eval(p)).rgb;
    return float4(active(uncovered(p)) ? xp + float4(coarse.eval(p)).rgb : xp, 1);
  }
)";
// GCR state (solution, residual, directions) is rewritten every cycle, so
// stores round to the nearest F16 value (kNearestF16Sksl).
constexpr auto nearest_source = kNearestF16Sksl;
// Finest grid only: the residual b - A x, or A x when `apply` is set. Pinned
// pixels give zero; a keeps the unknown flag, so a residual can feed a V-cycle
// as its right-hand side. The residual and everything solved from it carry a
// 2^12 gain (kResidualGain below): their small, smooth parts would otherwise
// fall into F16 subnormals, which GPUs may flush to zero.
constexpr auto operator_source = R"(
  uniform int apply;
  float4 main(float2 p) {
    float u = uncovered(p);
    if (!active(u)) return float4(0);
    float4 s = stencil(p, u);
    float3 ax = s.a * float4(x.eval(p)).rgb - s.rgb;
    return float4(nearest(apply != 0 ? ax : 4096 * (float4(b.eval(p)).rgb - ax)), 1);
  }
)";
// GCR scalars travel as three mantissas with a shared power-of-two exponent
// in a (biased into 0..1), so F16 keeps the range of squared residuals.
constexpr auto pack_source = R"(
  float4 pack(float3 d) {
    float m = max(max(abs(d.x), abs(d.y)), abs(d.z));
    if (m <= 0) return float4(0, 0, 0, 0.5);
    float e = floor(log2(m)) + 1;
    return float4(d * exp2(-e), (e + 256) / 512);
  }
  float3 unpack(float4 v) { return v.rgb * exp2(floor(v.a * 512 + 0.5) - 256); }
)";
// Dot products over 4x4 blocks, summed over the channels: (q·q_prev, q·q, r·q)
// for the new direction q = A z, the previous direction and the residual.
constexpr auto dots_source = R"(
  uniform shader residual; uniform shader image; uniform shader previous;
  float4 main(float2 c) {
    float3 sum = float3(0);
    for (float y = -1.5; y < 2; y += 1) for (float x = -1.5; x < 2; x += 1) {
      float2 q = 4 * c + float2(x, y);
      float3 d = float4(image.eval(q)).rgb;
      sum += float3(dot(d, float4(previous.eval(q)).rgb), dot(d, d), dot(float4(residual.eval(q)).rgb, d));
    }
    return pack(sum);
  }
)";
constexpr auto reduce_source = R"(
  uniform shader partial;
  float4 main(float2 c) {
    float3 sum = float3(0);
    for (float y = -1.5; y < 2; y += 1) for (float x = -1.5; x < 2; x += 1)
      sum += unpack(float4(partial.eval(4 * c + float2(x, y))));
    return pack(sum);
  }
)";
// One texel: (alpha, beta, |q'|^2 packed). The new direction is orthogonalized
// against the previous one in the A-image (beta); alpha minimizes the residual
// along it, so no cycle can increase the residual. A direction nearly parallel
// to the previous one restarts instead.
constexpr auto scalars_source = R"(
  uniform shader dots; uniform shader previous; uniform int first;
  float4 main(float2 p) {
    float3 d = unpack(float4(dots.eval(float2(0.5))));
    float4 last = float4(previous.eval(float2(0.5)));
    float lastNorm = first != 0 ? 0 : last.b * exp2(floor(last.a * 512 + 0.5) - 256);
    float beta = lastNorm > 0 ? d.x / lastNorm : 0;
    float norm = d.y - beta * d.x;
    if (norm <= 0.001 * d.y) { beta = 0; norm = d.y; }
    float alpha = norm > 0 ? clamp(d.z / norm, -1e4, 1e4) : 0;
    float e = norm > 0 ? floor(log2(norm)) + 1 : 0;
    return float4(alpha, beta, norm > 0 ? norm * exp2(-e) : 0, (e + 256) / 512);
  }
)";
// current - beta * previous (a direction or its A-image), or previous +
// sign * alpha * current (the solution step, or the residual update with
// sign -1). a keeps previous's alpha, the unknown flag of a residual.
constexpr auto combine_source = R"(
  uniform shader current; uniform shader previous; uniform shader scalars; uniform float direction;
  float4 main(float2 p) {
    float4 k = float4(scalars.eval(float2(0.5)));
    float3 c = float4(current.eval(p)).rgb;
    float4 o = float4(previous.eval(p));
    return direction != 0 ? float4(nearest(o.rgb + direction * k.r * c), o.a) : float4(nearest(c - k.g * o.rgb), 1);
  }
)";
constexpr auto compose_source = R"(
  uniform shader inputImage; uniform shader source; uniform shader solution;
  float4 main(float2 p) {
    float4 c = float4(inputImage.eval(p));
    float4 s = float4(source.eval(p + 1));
    if (s.a < 0.5) return c;
    float3 f = max(decodeTone(s.rgb + float4(solution.eval(p + 1)).rgb), float3(0));
    return float4(f * c.a, c.a);
  }
)";
sk_sp<SkRuntimeEffect> compile(const std::string& source) {
  auto result = SkRuntimeEffect::MakeForShader(SkString(source.c_str()));
  if (!result.effect) std::fprintf(stderr, "Seamless Blend: %s\n", result.errorText.c_str());
  return std::move(result.effect);
}
sk_sp<SkShader> raw(const sk_sp<SkImage>& image, const SkMatrix* local = nullptr) {
  return image ? image->makeRawShader(SkTileMode::kDecal, SkTileMode::kDecal, SkSamplingOptions{}, local) : nullptr;
}
struct Grid final { int width{}, height{}; };
// Pull-push fill (Solver::fill): pull averages the weighted children (rgb,
// weight); push keeps each cell's own value by its weight and takes the rest
// from the coarser fill. It extends the artwork's colors over uncovered pixels
// and gives the V-cycles a smooth initial correction instead of zero.
constexpr auto pull_source = R"(
  uniform shader fine; uniform float2 fineSize;
  float4 main(float2 c) {
    float3 sum = float3(0); float weight = 0;
    for (int k = 0; k < 4; ++k) {
      float2 q = 2 * c + float2(k == 0 || k == 2 ? -0.5 : 0.5, k < 2 ? -0.5 : 0.5);
      if (q.x > fineSize.x || q.y > fineSize.y) continue;
      float4 v = float4(fine.eval(q));
      sum += v.a * v.rgb; weight += v.a;
    }
    return float4(weight > 0 ? sum / weight : float3(0), min(weight, 1));
  }
)";
constexpr auto push_source = R"(
  uniform shader pulled; uniform shader coarse;
  float4 main(float2 p) {
    float4 v = float4(pulled.eval(p));
    return float4(v.a * v.rgb + (1 - v.a) * float4(coarse.eval(p)).rgb, 1);
  }
)";
struct LevelRuntimes final {
  sk_sp<SkRuntimeEffect> smooth = compile(std::string(level_source) + smooth_source);
  sk_sp<SkRuntimeEffect> restriction = compile(std::string(level_source) + restrict_source);
  sk_sp<SkRuntimeEffect> correct = compile(std::string(level_source) + correct_source);
  sk_sp<SkRuntimeEffect> pull = compile(pull_source);
  sk_sp<SkRuntimeEffect> push = compile(push_source);
  sk_sp<SkRuntimeEffect> apply = compile(std::string(nearest_source) + level_source + operator_source);
  sk_sp<SkRuntimeEffect> dots = compile(std::string(pack_source) + dots_source);
  sk_sp<SkRuntimeEffect> reduce = compile(std::string(pack_source) + reduce_source);
  sk_sp<SkRuntimeEffect> scalars = compile(std::string(pack_source) + scalars_source);
  sk_sp<SkRuntimeEffect> combine = compile(std::string(nearest_source) + combine_source);
  [[nodiscard]] bool valid() const noexcept {
    return smooth && restriction && correct && pull && push && apply && dots && reduce && scalars && combine;
  }
};
class Solver final {
 public:
  Solver(SkSurface& target, SceneDrawMetrics& metrics) : target_(target), metrics_(metrics) {}
  sk_sp<SkImage> render(Grid grid, const sk_sp<SkShader>& shader) {
    if (!shader) return nullptr;
    auto surface = target_.makeSurface(working_surface_info(grid.width, grid.height));
    if (!surface) return nullptr;
    ++metrics_.effect_surface_allocations;
    metrics_.largest_effect_surface_bytes = std::max(metrics_.largest_effect_surface_bytes,
        std::size_t(grid.width) * std::size_t(grid.height) * 8U);
    SkPaint paint; paint.setBlendMode(SkBlendMode::kSrc); paint.setShader(shader);
    surface->getCanvas()->drawPaint(paint); ++metrics_.draw_calls;
    return surface->makeImageSnapshot();
  }
  // One V-cycle on grids[level]; a null `x` is a zero initial error. `ring` is
  // the finest right-hand side, whose alpha flags its unknowns.
  sk_sp<SkImage> cycle(const std::vector<Grid>& grids, std::size_t level, sk_sp<SkImage> x, const sk_sp<SkImage>& b,
      const sk_sp<SkImage>& ring) {
    const bool coarsest = level + 1 == grids.size();
    if (!smooth(grids[level], level, x, b, coarsest ? 16 : 3) || coarsest) return x;
    SkRuntimeShaderBuilder restriction(runtimes().restriction);
    bind(restriction, grids[level], level, x, b);
    restriction.child("ring") = raw(ring);
    restriction.uniform("ringScale") = float(std::ldexp(1.0, int(level)));
    restriction.uniform("ringSize") = SkV2{float(grids[0].width), float(grids[0].height)};
    const auto residual = render(grids[level + 1], restriction.makeShader());
    const auto error = residual ? cycle(grids, level + 1, nullptr, residual, ring) : nullptr;
    if (!error) return nullptr;
    // Clamped, so the correction reaches cells at a free grid edge undiminished.
    const auto prolong = SkMatrix::Scale(2, 2);
    SkRuntimeShaderBuilder correct(runtimes().correct);
    bind(correct, grids[level], level, x, b);
    correct.child("coarse") = error->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
        SkSamplingOptions(SkFilterMode::kLinear), &prolong);
    x = render(grids[level], correct.makeShader());
    return x && smooth(grids[level], level, x, b, 3) ? x : nullptr;
  }
  // Pull-push fill of `seed` (rgb, weight 0 or 1): weighted cells keep their
  // color and the rest blend in coarser averages. The pyramid continues to a
  // single cell, so any weighted value reaches every cell.
  sk_sp<SkImage> fill(std::vector<Grid> grids, sk_sp<SkImage> seed) {
    while (grids.back().width > 1 || grids.back().height > 1)
      grids.push_back({(grids.back().width + 1) / 2, (grids.back().height + 1) / 2});
    std::vector<sk_sp<SkImage>> pulled{std::move(seed)};
    for (std::size_t level = 1; level < grids.size() && pulled.back(); ++level) {
      SkRuntimeShaderBuilder pull(runtimes().pull);
      pull.child("fine") = raw(pulled.back());
      pull.uniform("fineSize") = SkV2{float(grids[level - 1].width), float(grids[level - 1].height)};
      pulled.push_back(render(grids[level], pull.makeShader()));
    }
    if (!pulled.back()) return nullptr;
    const auto prolong = SkMatrix::Scale(2, 2);
    sk_sp<SkImage> filled;
    for (std::size_t level = grids.size(); level-- > 0;) {
      SkRuntimeShaderBuilder push(runtimes().push);
      push.child("pulled") = raw(pulled[level]);
      push.child("coarse") = filled ? filled->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp,
          SkSamplingOptions(SkFilterMode::kLinear), &prolong) : SkShaders::Color(SK_ColorTRANSPARENT);
      if (filled = render(grids[level], push.makeShader()); !filled) return nullptr;
    }
    return filled;
  }
  // The finest residual b - A x, or A x when `apply` is set (b then only
  // supplies the unknown flags).
  sk_sp<SkImage> operate(Grid grid, const sk_sp<SkImage>& x, const sk_sp<SkImage>& b, bool apply) {
    SkRuntimeShaderBuilder builder(runtimes().apply);
    bind(builder, grid, 0, x, b);
    builder.uniform("apply") = apply ? 1 : 0;
    return render(grid, builder.makeShader());
  }
  // GCR(1) scalars for the direction z with A-image `image`: the dot products
  // reduce to one texel on the GPU, so there is no readback.
  sk_sp<SkImage> scalars(Grid grid, const sk_sp<SkImage>& residual, const sk_sp<SkImage>& image,
      const sk_sp<SkImage>& previous_image, const sk_sp<SkImage>& previous) {
    grid = {(grid.width + 3) / 4, (grid.height + 3) / 4};
    SkRuntimeShaderBuilder dots(runtimes().dots);
    dots.child("residual") = raw(residual);
    dots.child("image") = raw(image);
    dots.child("previous") = previous_image ? raw(previous_image) : SkShaders::Color(SK_ColorTRANSPARENT);
    auto partial = render(grid, dots.makeShader());
    while (partial && (grid.width > 1 || grid.height > 1)) {
      grid = {(grid.width + 3) / 4, (grid.height + 3) / 4};
      SkRuntimeShaderBuilder reduce(runtimes().reduce);
      reduce.child("partial") = raw(partial);
      partial = render(grid, reduce.makeShader());
    }
    if (!partial) return nullptr;
    SkRuntimeShaderBuilder builder(runtimes().scalars);
    builder.child("dots") = raw(partial);
    builder.child("previous") = previous ? raw(previous) : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.uniform("first") = previous ? 0 : 1;
    return render({1, 1}, builder.makeShader());
  }
  // current - beta * previous when `sign` is 0, else previous + sign * alpha * current.
  sk_sp<SkImage> combine(Grid grid, const sk_sp<SkImage>& current, const sk_sp<SkImage>& previous,
      const sk_sp<SkImage>& scalars, float sign) {
    SkRuntimeShaderBuilder builder(runtimes().combine);
    builder.child("current") = raw(current);
    builder.child("previous") = raw(previous);
    builder.child("scalars") = raw(scalars);
    builder.uniform("direction") = sign;
    return render(grid, builder.makeShader());
  }
  static const LevelRuntimes& runtimes() {
    static const LevelRuntimes value;
    return value;
  }

 private:
  bool smooth(Grid grid, std::size_t level, sk_sp<SkImage>& x, const sk_sp<SkImage>& b, int count) {
    for (int i = 0; i < count; ++i)
      if (x = pass(runtimes().smooth, grid, level, x, b); !x) return false;
    return true;
  }
  static void bind(SkRuntimeShaderBuilder& builder, Grid grid, std::size_t level, const sk_sp<SkImage>& x,
      const sk_sp<SkImage>& b) {
    builder.child("x") = x ? raw(x) : SkShaders::Color(SK_ColorTRANSPARENT);
    builder.child("b") = raw(b);
    builder.uniform("levelScale") = float(std::ldexp(1.0, int(2 * level)));
    builder.uniform("halfCell") = float(std::ldexp(1.0, -int(level) - 1));
    builder.uniform("gridSize") = SkV2{float(grid.width), float(grid.height)};
    builder.uniform("finest") = level == 0 ? 1 : 0;
  }
  // Renders one pass over level `level` (size `grid`) bound as x and b.
  sk_sp<SkImage> pass(const sk_sp<SkRuntimeEffect>& effect, Grid grid, std::size_t level,
      const sk_sp<SkImage>& x, const sk_sp<SkImage>& b) {
    SkRuntimeShaderBuilder builder(effect);
    bind(builder, grid, level, x, b);
    return render(grid, builder.makeShader());
  }
  SkSurface& target_;
  SceneDrawMetrics& metrics_;
};
// The residual's gain in operator_source.
constexpr float kResidualGain = 4096;
// Each GCR step reduces the error two to three times on typical mattes, and
// a large region held by few pins still converges; Final adds cycles for
// smooth gradients on large stages.
int cycle_count(core::EvaluationQuality quality) noexcept {
  return quality == core::EvaluationQuality::final ? 8 : quality == core::EvaluationQuality::preview ? 6 : 4;
}
} // namespace

sk_sp<SkShader> seamless_blend_shader(SkSurface& target, const core::EvaluatedEffect& effect, core::Rect bounds,
    double scale, core::EvaluationQuality quality, const sk_sp<SkImage>& input, const sk_sp<SkShader>& backdrop,
    SceneDrawMetrics& metrics) {
  if (!input) return nullptr;
  if (!backdrop) return raw(input);
  static const auto seed_runtime = compile(std::string(transfer_source) + seed_source);
  static const auto source_runtime = compile(std::string(transfer_source) + source_source);
  static const auto target_runtime = compile(std::string(kLightAlphaSksl) + transfer_source + target_source);
  static const auto rhs_runtime = compile(rhs_source);
  static const auto init_runtime = compile(init_source);
  static const auto compose_runtime = compile(std::string(transfer_source) + compose_source);
  if (!seed_runtime || !source_runtime || !target_runtime || !rhs_runtime || !init_runtime || !compose_runtime) return nullptr;
  if (!Solver::runtimes().valid()) return nullptr;
  Solver solver(target, metrics);
  std::vector<Grid> grids{{input->width() + 2, input->height() + 2}};
  while (std::min(grids.back().width, grids.back().height) > 2)
    grids.push_back({(grids.back().width + 1) / 2, (grids.back().height + 1) / 2});
  const auto to_grid = SkMatrix::Translate(1, 1);
  SkRuntimeShaderBuilder seed_builder(seed_runtime);
  seed_builder.child("inputImage") = raw(input, &to_grid);
  const auto colors = solver.fill(grids, solver.render(grids[0], seed_builder.makeShader()));
  if (!colors) return nullptr;
  SkRuntimeShaderBuilder source_builder(source_runtime);
  source_builder.child("colors") = raw(colors);
  source_builder.child("inputImage") = raw(input, &to_grid);
  const auto source = solver.render(grids[0], source_builder.makeShader());
  if (!source) return nullptr;
  SkRuntimeShaderBuilder target_builder(target_runtime);
  target_builder.child("backdrop") = backdrop->makeWithLocalMatrix(to_grid);
  target_builder.child("source") = raw(source);
  const auto behind = solver.render(grids[0], target_builder.makeShader());
  const auto parameter = [&](std::string_view property, double base) {
    auto shader = effect_parameter(effect, property, base, bounds, scale);
    return shader ? shader->makeWithLocalMatrix(to_grid) : nullptr;
  };
  auto detail = parameter("seamless_blend.object_detail", effect.seamless_blend.object_detail);
  auto texture = parameter("seamless_blend.backdrop_texture", effect.seamless_blend.backdrop_texture);
  if (!behind || !detail || !texture) return nullptr;
  SkRuntimeShaderBuilder rhs_builder(rhs_runtime);
  rhs_builder.child("source") = raw(source);
  rhs_builder.child("target") = raw(behind);
  rhs_builder.child("objectDetail") = std::move(detail);
  rhs_builder.child("backdropTexture") = std::move(texture);
  rhs_builder.uniform("mode") = int(effect.seamless_blend.mode);
  const auto rhs = solver.render(grids[0], rhs_builder.makeShader());
  SkRuntimeShaderBuilder init_builder(init_runtime);
  init_builder.child("source") = raw(source);
  init_builder.child("target") = raw(behind);
  auto solution = rhs ? solver.fill(grids, solver.render(grids[0], init_builder.makeShader())) : nullptr;
  // GCR(1): each V-cycle preconditions a search direction that is
  // orthogonalized against the previous one and stepped by the residual-
  // minimizing amount. A plain V-cycle can overshoot modes its coarse grids
  // under-resolve (a large free region held by a few pins, or one-pixel pinned
  // lines) and diverge; the minimized residual cannot grow. The residual is
  // updated by recurrence: recomputing it from the F16 solution would add that
  // rounding every cycle, and the dot products would then chase the noise.
  sk_sp<SkImage> residual = solution ? solver.operate(grids[0], solution, rhs, false) : nullptr;
  sk_sp<SkImage> previous_direction, previous_image, scalars;
  for (int i = 0, count = cycle_count(quality); i < count && solution; ++i) {
    const bool last = i + 1 == count;
    auto direction = residual ? solver.cycle(grids, 0, nullptr, residual, rhs) : nullptr;
    auto image = direction ? solver.operate(grids[0], direction, rhs, true) : nullptr;
    scalars = image ? solver.scalars(grids[0], residual, image, previous_image, scalars) : nullptr;
    if (scalars && previous_direction) {
      direction = solver.combine(grids[0], direction, previous_direction, scalars, 0);
      image = direction && !last ? solver.combine(grids[0], image, previous_image, scalars, 0) : image;
    }
    solution = scalars && direction && image ? solver.combine(grids[0], direction, solution, scalars, 1 / kResidualGain) : nullptr;
    if (solution && !last) residual = solver.combine(grids[0], image, residual, scalars, -1);
    previous_direction = std::move(direction);
    previous_image = std::move(image);
  }
  if (!solution) return nullptr;
  SkRuntimeShaderBuilder compose(compose_runtime);
  compose.child("inputImage") = raw(input);
  compose.child("source") = raw(source);
  compose.child("solution") = raw(solution);
  return compose.makeShader();
}
} // namespace vecto::renderer::detail
