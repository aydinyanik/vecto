#include "skia_histogram.hpp"
#include "vecto/core/document_intents.hpp"
#include "skia_render_caches.hpp"
#include "skia_color_analysis.hpp"
#include <algorithm>

namespace vecto::renderer {
namespace {
thread_local HistogramRenderScope* scope{};
struct GainAnalysisKey {
  core::AutoGainMode mode{};
  double trim_low{}, trim_high{}, frame{};
  bool reference{};
  std::vector<core::EvaluatedEffect::ParameterMap> maps;
  std::shared_ptr<const std::uint8_t> identity;
  bool operator==(const GainAnalysisKey&) const = default;
};
GainAnalysisKey gain_analysis_key(const core::EvaluatedEffect& effect) {
  const auto& settings = effect.auto_gain;
  GainAnalysisKey key;
  key.mode = settings.mode; key.trim_low = settings.trim_low; key.trim_high = settings.trim_high;
  key.reference = settings.use_reference_frame;
  key.frame = key.reference ? settings.reference_frame : 0;
  if (key.reference) key.identity = effect.temporal_identity;
  const auto& maps = key.reference ? effect.auto_gain_reference_maps : effect.parameter_maps;
  for (const auto& map : maps) if (map.property == "auto_gain.analysis_mask") key.maps.push_back(map);
  return key;
}
struct InputKey {
  std::weak_ptr<const core::CanonicalPath> path;
  std::weak_ptr<const core::ImagePixels> image;
  std::weak_ptr<const core::VideoRetimeDraw> retime;
  std::weak_ptr<const std::uint8_t> input;
  core::EvaluatedSharedVector<core::EvaluatedAppearanceLayer> layers;
  core::EvaluatedAppearanceProgram appearance;
  std::vector<core::EvaluatedStyleProgram> prefix;
  std::vector<std::weak_ptr<const core::EvaluatedScene>> masks;
  core::Rect bounds;
  core::AffineTransform mapping;
  core::EvaluationQuality quality{};
  double scale{};
  std::size_t input_index{};
  bool stale{}, independent_strokes{};
  std::optional<GainAnalysisKey> analysis;
  bool operator==(const InputKey& other) const {
    return path.lock() == other.path.lock() && image.lock() == other.image.lock() &&
        retime.lock() == other.retime.lock() && input.lock() == other.input.lock() && layers == other.layers && appearance == other.appearance &&
        prefix == other.prefix && masks.size() == other.masks.size() &&
        std::ranges::equal(masks, other.masks, [](const auto& a, const auto& b) { return a.lock() == b.lock(); }) &&
        bounds == other.bounds && mapping == other.mapping &&
        quality == other.quality && scale == other.scale && input_index == other.input_index &&
        stale == other.stale && independent_strokes == other.independent_strokes && analysis == other.analysis;
  }
};
struct CachedKey { std::uint64_t entry{}, generation{}; InputKey key; };
struct CachedKeys { std::vector<CachedKey> keys; std::uint64_t generation{}; };
}
HistogramRenderScope::HistogramRenderScope(const core::EvaluatedScene& scene) {
  if (scope) return;
  root_ = true; session_ = scene.playback.session_id; scope = this;
}
HistogramRenderScope::~HistogramRenderScope() {
  if (!root_) return;
  application::HistogramService::instance().finish_frame(session_, seen_);
  scope = nullptr;
}
bool HistogramRenderScope::inspecting() {
  return scope && application::HistogramService::instance().needs_render(scope->session_);
}
std::uint64_t HistogramRenderScope::session() { return scope ? scope->session_ : 0; }
void HistogramRenderScope::seen(std::uint64_t entry) { if (scope) scope->seen_.push_back(entry); }

HistogramProbe::HistogramProbe(const core::DrawItem& item, core::EvaluationQuality quality,
    core::Rect bounds, double scale, core::AffineTransform mapping,
    const std::shared_ptr<const std::uint8_t>& input, std::size_t input_index)
    :bounds_(bounds),scale_(scale),world_(item.world_matrix) {
  if (!scope) return;
  auto& service = application::HistogramService::instance();
  for (const auto& request : service.requests(HistogramRenderScope::session(), item.owner)) {
    InputKey key{item.path, item.image_pixels, item.video_retime, input, item.appearance_layers,
        item.appearance_program, {}, {}, bounds, request.request.color_analysis?item.world_matrix:mapping, quality, scale, input_index,
        item.stale, item.independent_stroke_contours, {}};
    bool found_stage{};
    for (const auto& style : item.style_program) {
      auto prefix = style; prefix.effects.clear();
      for (const auto& effect : style.effects) {
        if (effect.effect == request.request.source.stage) {
          found_stage = true;
          if (effect.type == core::EffectType::auto_gain &&
              (request.request.domain == application::HistogramDomain::luminosity ||
               request.request.domain == application::HistogramDomain::saturation)) {
            key.analysis = gain_analysis_key(effect);
          }
          break;
        }
        prefix.effects.push_back(effect);
      }
      // Input masks may follow their target in the authoring list.
      if (found_stage) for (const auto& effect : style.effects)
        if (effect.type == core::EffectType::mask &&
            std::ranges::find(prefix.effects, effect.effect, &core::EvaluatedEffect::effect) == prefix.effects.end())
          prefix.effects.push_back(effect);
      for (auto& effect : prefix.effects) {
        if (effect.mask_scene) key.masks.push_back(effect.mask_scene);
        effect.mask_scene.reset();
        // Follow effect-cache ownership: source identities retain validity,
        // never whole temporal scene histories in analysis metadata.
        effect.temporal_samples = {}; effect.temporal_motion = {}; effect.temporal_geometry.reset();
        effect.datamosh_source.reset();
      }
      key.prefix.push_back(std::move(prefix));
      if (found_stage) break;
    }
    if (!found_stage) continue;
    HistogramRenderScope::seen(request.entry);
    auto& [keys, generation] = detail::render_caches().get<CachedKeys>();
    auto cached = std::ranges::find(keys, request.entry, &CachedKey::entry);
    if (cached == keys.end()) {
      if (keys.size() >= 128) keys.erase(keys.begin());
      keys.push_back({request.entry, ++generation, std::move(key)}); cached = keys.end() - 1;
    } else if (!(cached->key == key)) {
      cached->generation = ++generation; cached->key = std::move(key);
    }
    if (auto job = service.resolve(request, cached->generation)) jobs_.push_back(std::move(*job));
  }
}
HistogramProbe::~HistogramProbe() {
  for (const auto& job : jobs_) application::HistogramService::instance().complete(job, {});
}
void HistogramProbe::sample(SkCanvas& canvas, const core::Uuid& stage,
    const sk_sp<SkImage>& image, SceneDrawMetrics& metrics, const sk_sp<SkShader>& weight,
    const sk_sp<SkImage>& range, bool gain_analysis) {
  for (auto it = jobs_.begin(); it != jobs_.end();) {
    if (it->request.source.stage != stage) { ++it; continue; }
    const bool derived = it->request.domain == application::HistogramDomain::luminosity ||
        it->request.domain == application::HistogramDomain::saturation;
    if (derived != gain_analysis) { ++it; continue; }
    if (it->request.color_analysis) reduce_color_analysis(canvas,image,*it,bounds_,scale_,world_,metrics);
    else reduce_histogram(canvas, image, *it, metrics, weight, range);
    it = jobs_.erase(it);
  }
}
} // namespace vecto::renderer
