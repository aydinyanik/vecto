// Included by serialization.cpp: document-wide color re-encoding (Assign/Convert).
std::optional<Color> detail::decoded_document_color(std::string_view text) noexcept {
  return decoded_color(text);
}

ActionResult DocumentCodec::change_color_profile(Document& document, ColorProfile profile,
                                                 ColorProfileChange change) {
  const auto encoded = encode(document);
  Document changed(false);
  const ColorProfileRemap remap{profile, change};
  active_color_remap = &remap;
  const std::unique_ptr<const ColorProfileRemap, void (*)(const ColorProfileRemap*)> scope(
      &remap, [](const ColorProfileRemap*) { active_color_remap = nullptr; });
  auto result = decode(encoded, changed);
  if (!result.ok) return result;
  changed.color_profile_ = profile;
  retain_runtime_image_sources(document, changed);
  document = std::move(changed);
  return result;
}

ActionResult DocumentCodec::convert_cmyk_profile(Document& document, IccProfileRef profile) {
  if (profile && !valid_icc_reference(profile)) return {false, "invalid CMYK profile"};
  const auto encoded = encode(document);
  Document changed(false);
  const CmykProfileRemap remap{document_cmyk_converter(document), resolve_cmyk_converter(profile)};
  active_cmyk_remap = &remap;
  const std::unique_ptr<const CmykProfileRemap, void (*)(const CmykProfileRemap*)> scope(
      &remap, [](const CmykProfileRemap*) { active_cmyk_remap = nullptr; });
  auto result = decode(encoded, changed);
  if (!result.ok) return result;
  changed.cmyk_profile_ = std::move(profile);
  retain_runtime_image_sources(document, changed);
  document = std::move(changed);
  return result;
}
