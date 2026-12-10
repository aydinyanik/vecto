#include "skia_lens_flare_moon.hpp"
#include "skia_render_caches.hpp"
#include "skia_scene_draw_internal.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/lens_flare_textures.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMatrix.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSamplingOptions.h"
#include "include/core/SkShader.h"
#include "include/core/SkString.h"
#include "include/effects/SkRuntimeEffect.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace vecto::renderer::detail {
namespace {
// Lights the baked surface (lens_flare_moon_surface.cpp), so animating Phase costs one small
// shader and no bake. The sun stands on the disc's +x side. Lommel-Seeliger keeps the sunlit limb
// bright, a little Lambert gives the relief its form, and the baked horizon gives the long shadows
// by the terminator; they all flatten out under a high sun, as on a real full moon.
//   frame = (centre, radius); turn = the disc's (cos, sin); sun = direction from the viewer's side
//   sky = (how much relief shows, how much shadow shows, the edge's width, -)
//   occ = (Occlusion Response, light texel, -, -)
constexpr const char* kMoonEffect = R"(
  uniform shader surface;
  uniform shader visibility;
  uniform float3 tint;
  uniform int mode;
  uniform float4 occ;
  uniform float3 frame;
  uniform float2 turn;
  uniform float3 sun;
  uniform float4 sky;

  float expand(float s) {
    float a = min(s * s, 0.995);
    return (s < 0.0 ? -1.0 : 1.0) * a / (1.0 - a);
  }

  half4 main(float2 p) {
    float2 q = (p - frame.xy) / frame.z;
    float2 d = float2(turn.x * q.x + turn.y * q.y, turn.x * q.y - turn.y * q.x);
    float r = length(d);
    if (r >= 1.0) return half4(0);
    float z = sqrt(max(1.0 - r * r, 0.0));
    float3 n = float3(d, z);
    float high = dot(n, sun);
    if (high < -0.14) return half4(0);
    float4 baked = float4(surface.eval(p));
    float albedo = baked.r * baked.r;
    float3 slope = float3(expand(2.0 * baked.g - 1.0), expand(2.0 * baked.b - 1.0), 0.0);
    slope -= n * dot(slope, n);
    // Slopes fade out right at the edge: under a few pixels they only make specks.
    float limb = z * smoothstep(0.0, 0.28, z);
    float3 ground = normalize(n - slope * (limb * 1.15 * sky.x));
    float mu0 = mix(high, dot(ground, sun), smoothstep(0.08, 0.3, z));
    // A slope never goes fully dark where the sun stands well above the ground.
    mu0 = max(mu0, 0.32 * high);
    if (mu0 <= 0.0) return half4(0);

    float climb = max(high, 0.004) / sqrt(max(1.0 - high * high, 0.0001));
    float a = min(baked.a * baked.a, 0.995);
    float blocked = (a / (1.0 - a) - climb) / (0.02 + 0.09 * max(z, 0.18));
    float shade = 1.0 - smoothstep(0.0, 1.0, blocked);
    shade = mix(1.0, shade, smoothstep(0.1, 0.32, z) * smoothstep(0.92, 0.82, high) * sky.y);
    if (high < 0.0) shade *= smoothstep(-0.14, 0.0, high) * 0.8;

    float lommel = mu0 / (mu0 + max(z, 0.05));
    float light = max(albedo, 0.03) * mix(1.5 * lommel, mu0, 0.38) * shade * 0.95;
    // A photograph's shoulder and a touch of its contrast.
    float toned = pow(1.0 - exp(-1.75 * light), 1.18) * (1.0 - smoothstep(1.0 - sky.z, 1.0, r));

    float3 c = tint * toned;
    if (occ.x > 0.0) {
      float V = 1.0;
      if (mode == 1) V = clamp(float(visibility.eval(float2(0.5)).r), 0.0, 1.0);
      if (mode == 2) V = clamp(float(visibility.eval(float2(occ.y + 0.5, 0.5)).r), 0.0, 1.0);
      c *= pow(V, occ.x);
    }
    return half4(half3(c), half(clamp(max(max(c.r, c.g), c.b), 0.0, 1.0)));
  }
)";

const SkRuntimeEffect& moon_effect() {
  static const auto effect = [] {
    auto result = SkRuntimeEffect::MakeForShader(SkString(kMoonEffect));
    if (!result.effect) throw std::runtime_error(std::string("Lens Flare moon shader: ") + result.errorText.c_str());
    return result.effect;
  }();
  return *effect;
}

struct MoonKey final {
  const void* context{};
  std::int32_t seed{};
  std::int32_t size{};
  friend bool operator==(const MoonKey&, const MoonKey&) = default;
};
struct MoonEntry final {
  MoonKey key;
  sk_sp<SkImage> image;
  std::uint64_t used{};
};
// Bakes surfaces on one worker, oldest request first. It holds only CPU pixels: the drawing thread
// uploads what `take_finished` returns. A request not repeated for this many Moon draws is stale,
// which is how dragging Seed abandons the surfaces it passed: they stop early and are not uploaded.
constexpr std::uint64_t kMoonStaleDraws = 8;

class MoonBaker final {
 public:
  struct Finished final {
    std::int32_t seed{}, size{};
    std::uint64_t wanted{};
    core::LensFlareTexturePixels pixels;
  };

  ~MoonBaker() {
    {
      const std::lock_guard lock(mutex_);
      stopping_ = true;
      cancel_running_.store(true, std::memory_order_relaxed);
    }
    changed_.notify_all();
    if (worker_.joinable()) worker_.join();
  }

  void request(std::int32_t seed, std::int32_t size, std::uint64_t clock) {
    {
      const std::lock_guard lock(mutex_);
      if (!worker_.joinable()) worker_ = std::thread([this] { run(); });
      std::erase_if(queued_, [clock](const Job& job) { return clock - job.wanted > kMoonStaleDraws; });
      const bool is_running = running_ && running_->seed == seed && running_->size == size;
      if (is_running) running_->wanted = clock;
      if (running_ && clock - running_->wanted > kMoonStaleDraws)
        cancel_running_.store(true, std::memory_order_relaxed);
      if (is_running || std::any_of(finished_.begin(), finished_.end(), [&](const Finished& done) {
            return done.seed == seed && done.size == size;
          }))
        return;
      const auto queued = std::find_if(queued_.begin(), queued_.end(), [&](const Job& job) {
        return job.seed == seed && job.size == size;
      });
      if (queued != queued_.end()) {
        queued->wanted = clock;
        return;
      }
      queued_.push_back({seed, size, clock});
    }
    changed_.notify_all();
  }

  [[nodiscard]] std::vector<Finished> take_finished() {
    const std::lock_guard lock(mutex_);
    return std::exchange(finished_, {});
  }

 private:
  struct Job final {
    std::int32_t seed{}, size{};
    std::uint64_t wanted{};
  };

  void run() {
    std::unique_lock lock(mutex_);
    while (true) {
      changed_.wait(lock, [this] { return stopping_ || !queued_.empty(); });
      if (stopping_) return;
      running_ = queued_.front();
      queued_.pop_front();
      cancel_running_.store(false, std::memory_order_relaxed);
      const Job job = *running_;
      lock.unlock();
      auto pixels = core::generate_lens_flare_moon_surface(job.size, job.seed, &cancel_running_);
      lock.lock();
      if (!pixels.bytes.empty()) finished_.push_back({job.seed, job.size, running_->wanted, std::move(pixels)});
      running_.reset();
    }
  }

  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<Job> queued_;
  std::optional<Job> running_;
  std::vector<Finished> finished_;
  std::atomic<bool> cancel_running_{false};
  bool stopping_{false};
  std::thread worker_;  // last: it stops before the state above goes away
};

// Bounded at a few surfaces (about 22 MB each at 2048 px with mipmaps). The least recently drawn
// leaves first.
struct MoonCache final {
  std::array<MoonEntry, 4> entries;
  std::uint64_t clock{};
  MoonBaker baker;
  // A smooth body with no relief, for a live frame before any surface of this context exists.
  sk_sp<SkImage> smooth_body;
  const void* smooth_body_context{};
};

MoonEntry& least_recently_drawn(MoonCache& cache) {
  return *std::min_element(cache.entries.begin(), cache.entries.end(),
                           [](const MoonEntry& a, const MoonEntry& b) { return a.used < b.used; });
}

void upload_finished_bakes(SkCanvas& canvas, MoonCache& cache, SceneDrawMetrics& metrics) {
  for (const auto& done : cache.baker.take_finished()) {
    if (cache.clock - done.wanted > kMoonStaleDraws) continue;
    auto image = upload_lens_flare_pixels(canvas, done.pixels, metrics);
    least_recently_drawn(cache) = {{canvas.recordingContext(), done.seed, done.size}, std::move(image), ++cache.clock};
  }
}

const sk_sp<SkImage>& smooth_moon_body(SkCanvas& canvas, MoonCache& cache, SceneDrawMetrics& metrics) {
  if (!cache.smooth_body || cache.smooth_body_context != canvas.recordingContext()) {
    // Mid albedo, level slopes (companded zero is .5), an open horizon.
    const core::LensFlareTexturePixels pixel{1, 1, 4, {161, 128, 128, 0}};
    cache.smooth_body = upload_lens_flare_pixels(canvas, pixel, metrics);
    cache.smooth_body_context = canvas.recordingContext();
  }
  return cache.smooth_body;
}

sk_sp<SkImage> moon_surface(SkCanvas& canvas, std::int32_t seed, double stage_pixels, SceneDrawMetrics& metrics) {
  const std::int32_t size = stage_pixels > 1100 ? 2048 : stage_pixels > 360 ? 1024 : 512;
  const void* context = canvas.recordingContext();
  auto& cache = render_caches().get<MoonCache>();
  ++cache.clock;
  upload_finished_bakes(canvas, cache, metrics);

  MoonEntry* same_seed = nullptr;   // this Seed's largest surface
  MoonEntry* latest = nullptr;      // the surface drawn last, of any Seed
  for (auto& entry : cache.entries) {
    if (!entry.image || entry.key.context != context) continue;
    if (entry.key.seed == seed && (!same_seed || entry.key.size > same_seed->key.size)) same_seed = &entry;
    if (!latest || entry.used > latest->used) latest = &entry;
  }
  // A larger surface of this Seed serves too, so zooming out or shrinking the Moon never bakes.
  if (same_seed && same_seed->key.size >= size) {
    same_seed->used = cache.clock;
    return same_seed->image;
  }

  if (!progressive_draw_active()) {
    auto image = upload_lens_flare_pixels(canvas, core::generate_lens_flare_moon_surface(size, seed), metrics);
    least_recently_drawn(cache) = {{context, seed, size}, image, cache.clock};
    return image;
  }

  // A new Seed gets its smallest surface first, so it shows soon even when a large one is due.
  if (!same_seed && size > 512) cache.baker.request(seed, 512, cache.clock);
  cache.baker.request(seed, size, cache.clock);
  metrics.paint_refine_pending = true;
  ++metrics.provisional_effect_stages;
  if (auto* stand_in = same_seed ? same_seed : latest) {
    stand_in->used = cache.clock;
    return stand_in->image;
  }
  return smooth_moon_body(canvas, cache, metrics);
}
} // namespace

void draw_lens_flare_moon(SkCanvas& canvas, const core::EvaluatedLensFlare& flare, const core::LensFlareInstance& instance,
                          const LensFlareTexturePass& pass, SceneDrawMetrics& metrics) {
  const double half_size = instance.radius / core::lens_flare_moon_disc;
  const double reach = half_size * std::numbers::sqrt2;
  const double left = std::max(instance.center.x - reach, flare.frame.x);
  const double top = std::max(instance.center.y - reach, flare.frame.y);
  const double right = std::min(instance.center.x + reach, flare.frame.x + flare.frame.width);
  const double bottom = std::min(instance.center.y + reach, flare.frame.y + flare.frame.height);
  if (right <= left || bottom <= top) return;

  const SkMatrix stage = canvas.getTotalMatrix();
  const double scale = std::max(double(stage.getMaxScale()), 1e-3);
  const auto image = moon_surface(canvas, std::int32_t(instance.seed), 2. * half_size * scale, metrics);
  if (!image) return;

  // Surface pixels -> artboard units: centred, scaled, turned to the instance.
  SkMatrix local = SkMatrix::Translate(float(instance.center.x), float(instance.center.y));
  local.preRotate(float(instance.angle * 180. / std::numbers::pi));
  local.preScale(float(2. * half_size / image->width()), float(2. * half_size / image->height()));
  local.preTranslate(-.5f * float(image->width()), -.5f * float(image->height()));
  const SkSamplingOptions sampling(SkFilterMode::kLinear, SkMipmapMode::kLinear);

  // Phase is the share of the disc that is lit: lit = (1 + cos(sun's angle from the viewer)) / 2.
  const double sun_angle = std::acos(std::clamp(2. * instance.moon_phase - 1., -1., 1.));
  const double sine = std::sin(sun_angle);
  const auto ramp = [](double low, double high, double value) {
    const double t = std::clamp((value - low) / (high - low), 0., 1.);
    return t * t * (3. - 2. * t);
  };

  const auto color = working_color(instance.color);
  SkColor4f light = pass.light;
  if (pass.mode == LensFlareTexturePass::Mode::population)
    light = instance.light < pass.light_colors.size() ? pass.light_colors[instance.light] : SkColor4f{1, 1, 1, 1};
  const float energy = float(instance.energy) * color.fA;

  SkRuntimeShaderBuilder builder(sk_ref_sp(&moon_effect()));
  builder.child("surface") = image->makeRawShader(SkTileMode::kClamp, SkTileMode::kClamp, sampling, &local);
  builder.child("visibility") = pass.visibility ? pass.visibility : SkShaders::Color(SK_ColorTRANSPARENT);
  builder.uniform("tint") = SkV3{color.fR * light.fR * energy, color.fG * light.fG * energy, color.fB * light.fB * energy};
  builder.uniform("mode") = int(pass.mode);
  builder.uniform("occ") = SkV4{float(instance.occlusion_response), float(instance.light), 0, 0};
  builder.uniform("frame") = SkV3{float(instance.center.x), float(instance.center.y), float(instance.radius)};
  builder.uniform("turn") = SkV2{float(std::cos(instance.angle)), float(std::sin(instance.angle))};
  builder.uniform("sun") = SkV3{float(sine), 0, float(std::cos(sun_angle))};
  builder.uniform("sky") = SkV4{float(.22 + .78 * ramp(.08, .9, sine)), float(ramp(.1, .3, sine)),
                                float(1.5 / std::max(instance.radius * scale, 1.)), 0};

  SkPaint paint;
  paint.setShader(builder.makeShader());
  paint.setBlender(pass.blender);
  canvas.drawRect(SkRect::MakeLTRB(float(left), float(top), float(right), float(bottom)), paint);
  ++metrics.draw_calls;
}
} // namespace vecto::renderer::detail
