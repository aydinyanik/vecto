AppearanceProbeResolver RectangleEvaluator::reference_appearance_resolver(
    const Document& document, const Uuid& consumer) {
  return [this, &document, consumer](const Uuid& source, std::span<const Point> positions) {
    return sample_reference_appearance(document, source, consumer, positions);
  };
}
AppearanceProbeResult RectangleEvaluator::sample_reference_appearance(const Document& document,
    const Uuid& source, const Uuid& consumer, std::span<const Point> positions) {
  const auto fail = [](std::string reason) { return AppearanceProbeResult{{}, "Halftone: " + std::move(reason)}; };
  if (!appearance_probe_renderer_) return fail("processed appearance sampling is unavailable");
  if (positions.empty()) return {};
  if (positions.size() > 65536 || appearance_probe_depth_ >= 8)
    return fail("source dependency is cyclic or exceeds the sampling budget");
  const auto* board = document.owning_artboard(source);
  if (!board || !document.object_of(source)) return fail("source is unavailable");
  for (std::optional<Uuid> cursor{consumer}; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == source) return fail("source cannot contain its consuming generator");
  if (!appearance_probe_cache_) appearance_probe_cache_ = std::make_shared<AppearanceProbeCache>();
  auto& entries = appearance_probe_cache_->entries;
  for (const auto& entry : entries)
    if (entry.reference && entry.document == document.id() && entry.revision == document.mutation_revision() &&
        entry.sampler == source && entry.consumer == consumer && std::ranges::equal(entry.positions, positions))
      return entry.result;
  std::string error;
  auto captured = capture_reference_scene(document, source, consumer, trim_frame_, error);
  if (!captured) return fail(error);
  auto& scene = *captured;
  for (auto& entry : entries)
    if (entry.reference && entry.document == document.id() && entry.sampler == source &&
        entry.consumer == consumer && entry.source_scene && std::ranges::equal(entry.positions, positions) &&
        same_reference_scene(*entry.source_scene, scene)) {
      entry.revision = document.mutation_revision();
      return entry.result;
    }
  auto result = appearance_probe_renderer_(scene, positions);
  if (result.warning || result.colors.size() != positions.size())
    return fail(result.warning.value_or("source appearance publication is incomplete"));
  if (entries.size() == 8) entries.erase(entries.begin());
  entries.push_back({document.id(), source, consumer, document.mutation_revision(),
      {positions.begin(), positions.end()}, result, true, std::make_shared<const EvaluatedScene>(std::move(scene))});
  return result;
}
