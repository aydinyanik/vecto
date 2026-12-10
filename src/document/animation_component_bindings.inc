void sort_animated_ramps(Document& doc, const Uuid& owner) {
  const auto less_stop=[](const GradientStop& a,const GradientStop& b) {
    return std::tie(a.offset,a.id.text())<std::tie(b.offset,b.id.text());
  };
  if (auto* swatch=doc.mutable_find<SwatchIntent>(owner)) {  // Sampled gradient swatch stop positions.
    std::ranges::sort(swatch->stops,less_stop);
    return;
  }
  const auto less=[](const GradientStop& a,const GradientStop& b) {
    return std::tie(a.offset,a.id.text())<std::tie(b.offset,b.id.text());
  };
  // The owner's own entries, a Style definition's, and its Rasterize nodes' fills.
  for (const auto& target : owner_appearance_targets(doc, owner)) {
    auto* entries = doc.appearance.mutable_appearance_entries(target);
    if (!entries) continue;
    for (auto& entry : *entries) {
      normalize_sampled_noise(entry.material.noise);
      sort_stroke_width_profile(entry.stroke_width_profile);
      std::ranges::sort(entry.material.stops,less);
      if (entry.path_length_material) {
        normalize_sampled_noise(entry.path_length_material->noise);
        std::ranges::sort(entry.path_length_material->stops,less);
      }
    }
  }
}
