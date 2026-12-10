#pragma once
// LOTTIE-008: measured web/mobile delivery. Profiles, recipes, budgets and the
// delivery report configure or describe an output job; none is authored state.
#include "vecto/application/lottie_export.hpp"
#include <memory>
#include <optional>
#include <span>

namespace vecto::application {
// Versioned capability profiles. A profile names one exact player/backend and how
// it was qualified. Pending profiles are listed for transparency but never offered
// as ready; a desktop run does not certify a native mobile player.
inline constexpr int lottie_profile_schema = 1;
enum class LottieProfileStatus { desktop_qualified, pending };
struct LottieProfile final {
  std::string_view id, name, player, version, backend, qualification;
  LottieProfileStatus status{LottieProfileStatus::pending};
  bool embedded_images{}, sidecar_images{};
};
[[nodiscard]] std::span<const LottieProfile> lottie_profiles() noexcept;
[[nodiscard]] const LottieProfile* find_lottie_profile(std::string_view id) noexcept;
// Capability intersection of a completed candidate with one profile; empty when deliverable.
[[nodiscard]] std::string lottie_profile_blocker(const LottieProfile&, const LottieCandidate&);

// A reusable output recipe (named preset). Applying it edits only the export draft.
struct LottieRecipe final {
  std::string name, profile{"lottie-web-svg"};
  LottieQuality quality{LottieQuality::high};
  double fps{};  // 0 keeps the artboard's playback FPS.
  LottieAssetDelivery delivery{LottieAssetDelivery::embedded};
  std::size_t budget_bytes{};  // 0: no size budget.
  bool builtin{};
  // Per-row choices of this document's draft (see LottieSnapshot). Never part of a
  // named recipe's text: named recipes are document-independent.
  std::map<std::string,int> raster_density;
  std::set<std::string> excluded;
  // Equality of the named-recipe settings, ignoring name, origin and per-row choices.
  [[nodiscard]] bool same_settings(const LottieRecipe&) const noexcept;
  // Named settings and per-row choices: the whole draft.
  [[nodiscard]] bool same_draft(const LottieRecipe& other) const noexcept {
    return same_settings(other) && raster_density == other.raster_density && excluded == other.excluded;
  }
  // Equality of what changes the candidate (quality, FPS, delivery, per-row choices);
  // profile and budget only change how the same JSON is judged.
  [[nodiscard]] bool same_output(const LottieRecipe&) const noexcept;
};
inline constexpr std::array<std::size_t, 5> lottie_budget_choices{0, 100'000, 250'000, 500'000, 1'000'000};
inline constexpr std::size_t lottie_recipe_limit = 64;
[[nodiscard]] std::vector<LottieRecipe> builtin_lottie_recipes();
// Canonical versioned text for preferences; parse rejects unknown or invalid values.
[[nodiscard]] std::string lottie_recipe_text(const LottieRecipe&);
[[nodiscard]] std::optional<LottieRecipe> parse_lottie_recipe(std::string_view);

// Structure a player decodes from the JSON: precomposition references are expanded
// into the layer instances the player creates.
struct LottieComplexity final {
  std::size_t layers{}, instantiated_layers{}, precomps{}, precomp_layers{}, image_layers{}, shape_layers{}, null_layers{};
  std::size_t image_assets{}, shape_items{}, paths{}, path_vertices{}, animated_properties{}, keyframes{};
  std::size_t max_depth{};
};
[[nodiscard]] LottieComplexity decode_lottie_complexity(std::string_view json);

// JSON plus published sidecar files.
[[nodiscard]] std::size_t lottie_delivered_bytes(const LottieCandidate&) noexcept;
// One measured alternative to an exceeded budget. Offered, never applied implicitly.
struct LottieBudgetChoice final {
  std::string label;
  LottieRecipe recipe;
  std::size_t bytes{};
  bool exportable{}, within{};
  std::string diagnostic;
  // The measured alternative itself, so applying the choice reuses it.
  std::shared_ptr<const LottieCandidate> candidate;
};
// Returns an already analyzed candidate of the same capture for a recipe, or null.
using LottieCandidateReuse = std::function<std::shared_ptr<const LottieCandidate>(const LottieRecipe&)>;
// Worker-only: analyzes single- and combined-setting alternatives of the same capture,
// taking any `reuse` candidate instead of analyzing that alternative again.
[[nodiscard]] std::vector<LottieBudgetChoice> measure_lottie_budget_choices(const LottieSnapshot&,
    const LottieRecipe&, std::stop_token = {}, const LottieCandidateReuse& reuse = {});
struct LottieDeliveryMeasurement final {
  std::size_t transfer_bytes{};
  std::string transfer_method;
  std::vector<LottieBudgetChoice> choices;
};
// Saved report: recipe, profile, source revision, conversions/errors, bytes and complexity.
[[nodiscard]] std::string lottie_delivery_report(const LottieCandidate&, const LottieRecipe&,
    const LottieDeliveryMeasurement&);
} // namespace vecto::application
