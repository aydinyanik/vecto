// LOTTIE-008: capability profiles, reusable recipes, size budgets and the delivery report.
#include "vecto/application/lottie_delivery.hpp"
#include "lottie_internal.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace vecto::application {
namespace {
constexpr std::array<LottieProfile, 5> profiles{{
    {"lottie-web-svg", "lottie-web — SVG renderer", "lottie-web", "5.13.0", "SVG",
        "Bundled offline player replayed against Final references in headless Chromium on the Linux desktop. "
        "Windows reference machine pending.", LottieProfileStatus::desktop_qualified, true, true},
    {"skottie", "Skottie — Skia", "Skottie", "Skia m152 (b6d1062)", "Skia raster / Ganesh",
        "Pinned Skia build replayed against Final references on the Linux desktop. Windows reference machine pending.",
        LottieProfileStatus::desktop_qualified, true, true},
    {"lottie-ios", "lottie-ios — native iOS", "lottie-ios", "not pinned", "Core Animation",
        "Pending: no pinned player build and no physical iOS device has run the fixtures.", LottieProfileStatus::pending, true, true},
    {"lottie-android", "lottie-android — native Android", "lottie-android", "not pinned", "Android Canvas",
        "Pending: no pinned player build and no physical Android device has run the fixtures.", LottieProfileStatus::pending, true, true},
    {"dotlottie", "dotLottie package", "dotLottie player", "not pinned", "Zip package",
        "Pending: no compatible offline dotLottie player is bundled, so a package cannot be previewed or verified.",
        LottieProfileStatus::pending, true, true},
}};
std::string_view quality_key(LottieQuality quality) { return quality == LottieQuality::balanced ? "balanced" : "high"; }
std::string_view delivery_key(LottieAssetDelivery delivery) { return delivery == LottieAssetDelivery::sidecar ? "sidecar" : "embedded"; }
bool valid_fps(double fps) { return std::ranges::find(lottie_output_fps_choices, fps) != lottie_output_fps_choices.end(); }
bool valid_budget(std::size_t bytes) { return std::ranges::find(lottie_budget_choices, bytes) != lottie_budget_choices.end(); }
} // namespace

std::span<const LottieProfile> lottie_profiles() noexcept { return profiles; }
const LottieProfile* find_lottie_profile(std::string_view id) noexcept {
  const auto found = std::ranges::find(profiles, id, &LottieProfile::id);
  return found == profiles.end() ? nullptr : &*found;
}
std::string lottie_profile_blocker(const LottieProfile& profile, const LottieCandidate& candidate) {
  if(profile.status != LottieProfileStatus::desktop_qualified)
    return std::string(profile.name) + " is not qualified: " + std::string(profile.qualification);
  if(!candidate.assets.empty() && candidate.delivery == LottieAssetDelivery::sidecar && !profile.sidecar_images)
    return std::string(profile.name) + " does not load sidecar image files";
  if(!candidate.assets.empty() && candidate.delivery == LottieAssetDelivery::embedded && !profile.embedded_images)
    return std::string(profile.name) + " does not load embedded image data";
  return {};
}

bool LottieRecipe::same_settings(const LottieRecipe& other) const noexcept {
  return profile == other.profile && quality == other.quality && fps == other.fps && delivery == other.delivery &&
      budget_bytes == other.budget_bytes;
}
bool LottieRecipe::same_output(const LottieRecipe& other) const noexcept {
  return quality == other.quality && fps == other.fps && delivery == other.delivery && raster_density == other.raster_density &&
      excluded == other.excluded;
}
std::vector<LottieRecipe> builtin_lottie_recipes() {
  LottieRecipe web{.name = "Web · High", .builtin = true, .raster_density = {}, .excluded = {}};
  LottieRecipe compact{.name = "Web · Compact", .quality = LottieQuality::balanced, .fps = 30,
      .delivery = LottieAssetDelivery::sidecar, .budget_bytes = 250'000, .builtin = true,
      .raster_density = {}, .excluded = {}};
  LottieRecipe skottie{.name = "Skottie · High", .profile = "skottie", .builtin = true,
      .raster_density = {}, .excluded = {}};
  return {web, compact, skottie};
}
std::string lottie_recipe_text(const LottieRecipe& recipe) {
  using lottie_detail::number;
  return "lottie-recipe/1;profile=" + recipe.profile + ";quality=" + std::string(quality_key(recipe.quality)) +
      ";fps=" + number(recipe.fps) + ";images=" + std::string(delivery_key(recipe.delivery)) +
      ";budget=" + std::to_string(recipe.budget_bytes) + ";name=" + recipe.name;
}
std::optional<LottieRecipe> parse_lottie_recipe(std::string_view text) {
  constexpr std::string_view header = "lottie-recipe/1;";
  if(!text.starts_with(header)) return std::nullopt;
  text.remove_prefix(header.size());
  LottieRecipe recipe;
  unsigned seen{};
  // `name` is last and may contain any character, including ';'.
  while(!text.empty()) {
    const auto equals = text.find('=');
    if(equals == std::string_view::npos) return std::nullopt;
    const auto key = text.substr(0, equals);
    text.remove_prefix(equals + 1);
    if(key == "name") { recipe.name = std::string(text); seen |= 32; break; }
    const auto end = std::min(text.find(';'), text.size());
    const auto value = text.substr(0, end);
    text.remove_prefix(std::min(end + 1, text.size()));
    if(key == "profile") { recipe.profile = std::string(value); seen |= 1; }
    else if(key == "quality") {
      if(value != "high" && value != "balanced") return std::nullopt;
      recipe.quality = value == "balanced" ? LottieQuality::balanced : LottieQuality::high; seen |= 2;
    } else if(key == "fps") {
      double fps{};
      if(std::from_chars(value.data(), value.data() + value.size(), fps).ec != std::errc{} || !valid_fps(fps)) return std::nullopt;
      recipe.fps = fps; seen |= 4;
    } else if(key == "images") {
      if(value != "embedded" && value != "sidecar") return std::nullopt;
      recipe.delivery = value == "sidecar" ? LottieAssetDelivery::sidecar : LottieAssetDelivery::embedded; seen |= 8;
    } else if(key == "budget") {
      std::size_t bytes{};
      if(std::from_chars(value.data(), value.data() + value.size(), bytes).ec != std::errc{} || !valid_budget(bytes)) return std::nullopt;
      recipe.budget_bytes = bytes; seen |= 16;
    } else return std::nullopt;
  }
  if(seen != 63 || recipe.name.empty() || recipe.name.size() > 80 || !find_lottie_profile(recipe.profile)) return std::nullopt;
  return recipe;
}

std::size_t lottie_delivered_bytes(const LottieCandidate& candidate) noexcept {
  return candidate.json.size() + candidate.sidecar_bytes();
}
std::vector<LottieBudgetChoice> measure_lottie_budget_choices(const LottieSnapshot& snapshot, const LottieRecipe& recipe,
    std::stop_token stop, const LottieCandidateReuse& reuse) {
  const auto* board = snapshot.output.document.find_artboard(snapshot.output.artboard);
  const double source_fps = board ? board->timeline.fps : 0;
  const double effective = recipe.fps > 0 ? recipe.fps : source_fps;
  std::vector<std::pair<std::string, LottieRecipe>> options;
  const auto add = [&](std::string label, LottieRecipe option) {
    if(option.same_settings(recipe)) return;
    for(const auto& [_, existing] : options) if(existing.same_settings(option)) return;
    option.name = label; option.builtin = false;
    options.emplace_back(std::move(label), std::move(option));
  };
  auto balanced = recipe; balanced.quality = LottieQuality::balanced;
  add("Balanced quality", balanced);
  auto sidecar = recipe; sidecar.delivery = LottieAssetDelivery::sidecar;
  add("Sidecar image files", sidecar);
  auto lowest = recipe;
  for(const double fps : {30., 24.}) if(effective > fps) {
    auto rate = recipe; rate.fps = fps; add(lottie_detail::number(fps) + " fps output", rate); lowest.fps = fps;
  }
  auto combined = lowest; combined.quality = LottieQuality::balanced; combined.delivery = LottieAssetDelivery::sidecar;
  add("Balanced · sidecar images" + (lowest.fps != recipe.fps ? " · " + lottie_detail::number(lowest.fps) + " fps" : std::string{}), combined);
  std::vector<LottieBudgetChoice> result;
  for(auto& [label, option] : options) {
    if(stop.stop_requested()) throw std::runtime_error("Lottie budget measurement canceled");
    auto candidate = reuse ? reuse(option) : nullptr;
    if(!candidate) {
      auto capture = snapshot; capture.fps = option.fps; capture.delivery = option.delivery; capture.raster_density = option.raster_density;
      capture.excluded = option.excluded;
      candidate = std::make_shared<const LottieCandidate>(analyze_lottie(std::move(capture), option.quality, stop));
    }
    // Sidecar delivery only differs when the output has image assets.
    if(option.delivery != recipe.delivery && candidate->assets.empty() && option.quality == recipe.quality && option.fps == recipe.fps) continue;
    LottieBudgetChoice choice{.label = label, .recipe = option, .bytes = lottie_delivered_bytes(*candidate),
        .exportable = candidate->exportable(), .diagnostic = candidate->diagnostic, .candidate = candidate};
    choice.within = choice.exportable && recipe.budget_bytes > 0 && choice.bytes <= recipe.budget_bytes;
    result.push_back(std::move(choice));
  }
  std::ranges::stable_sort(result, {}, &LottieBudgetChoice::bytes);
  return result;
}

std::string lottie_delivery_report(const LottieCandidate& candidate, const LottieRecipe& recipe,
    const LottieDeliveryMeasurement& measurement) {
  using lottie_detail::number; using lottie_detail::quote;
  const auto* profile = find_lottie_profile(recipe.profile);
  const auto complexity = candidate.exportable() ? decode_lottie_complexity(candidate.json) : LottieComplexity{};
  const auto delivered = lottie_delivered_bytes(candidate);
  const bool over = recipe.budget_bytes > 0 && delivered > recipe.budget_bytes;
  const auto blocker = profile ? lottie_profile_blocker(*profile, candidate) : std::string("Unknown profile");
  std::string text = "{\"format\":\"Vecto Lottie delivery report\",\"schema\":1,\"profileSchema\":" + std::to_string(lottie_profile_schema) +
      ",\"recipe\":{\"name\":" + quote(recipe.name) + ",\"profile\":" + quote(recipe.profile) + ",\"quality\":" +
      quote(lottie_quality_name(recipe.quality)) + ",\"fps\":" + number(recipe.fps) + ",\"images\":" +
      quote(lottie_asset_delivery_name(recipe.delivery)) + ",\"budgetBytes\":" + std::to_string(recipe.budget_bytes) + '}';
  if(profile)
    text += ",\"profile\":{\"id\":" + quote(profile->id) + ",\"name\":" + quote(profile->name) + ",\"player\":" + quote(profile->player) +
        ",\"version\":" + quote(profile->version) + ",\"backend\":" + quote(profile->backend) + ",\"status\":" +
        quote(profile->status == LottieProfileStatus::desktop_qualified ? "Desktop-qualified" : "Pending") +
        ",\"qualification\":" + quote(profile->qualification) + ",\"blocker\":" + quote(blocker) + '}';
  text += ",\"sourceRevision\":" + std::to_string(candidate.source_revision) + ",\"measurement\":" +
      quote(candidate.exportable() ? "Measured" : "Partial") + ",\"diagnostic\":" + quote(candidate.diagnostic) +
      ",\"bytes\":{\"json\":" + std::to_string(candidate.json.size()) + ",\"sidecar\":" + std::to_string(candidate.sidecar_bytes()) +
      ",\"delivered\":" + std::to_string(delivered) + ",\"transfer\":" + std::to_string(measurement.transfer_bytes) +
      ",\"transferMethod\":" + quote(measurement.transfer_method) + '}' +
      ",\"complexity\":{\"layers\":" + std::to_string(complexity.layers) + ",\"instantiatedLayers\":" + std::to_string(complexity.instantiated_layers) +
      ",\"precomps\":" + std::to_string(complexity.precomps) + ",\"precompLayers\":" + std::to_string(complexity.precomp_layers) +
      ",\"imageLayers\":" + std::to_string(complexity.image_layers) + ",\"shapeLayers\":" + std::to_string(complexity.shape_layers) +
      ",\"nullLayers\":" + std::to_string(complexity.null_layers) + ",\"imageAssets\":" + std::to_string(complexity.image_assets) +
      ",\"shapeItems\":" + std::to_string(complexity.shape_items) + ",\"paths\":" + std::to_string(complexity.paths) +
      ",\"pathVertices\":" + std::to_string(complexity.path_vertices) + ",\"animatedProperties\":" + std::to_string(complexity.animated_properties) +
      ",\"keyframes\":" + std::to_string(complexity.keyframes) + ",\"maxDepth\":" + std::to_string(complexity.max_depth) + '}' +
      ",\"budget\":{\"bytes\":" + std::to_string(recipe.budget_bytes) + ",\"status\":" +
      quote(recipe.budget_bytes == 0 ? "None" : over ? "Exceeded" : "Within") + ",\"choices\":[";
  bool first = true;
  for(const auto& choice : measurement.choices) {
    if(!first) text += ',';
    first = false;
    text += "{\"label\":" + quote(choice.label) + ",\"recipe\":" + quote(lottie_recipe_text(choice.recipe)) + ",\"bytes\":" +
        std::to_string(choice.bytes) + ",\"exportable\":" + (choice.exportable ? "true" : "false") + ",\"within\":" +
        (choice.within ? "true" : "false") + ",\"diagnostic\":" + quote(choice.diagnostic) + '}';
  }
  return text + "]},\"analysis\":" + candidate.report() + '}';
}
} // namespace vecto::application
