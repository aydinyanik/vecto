// Included by serialization.cpp inside its anonymous namespace.
// Set only while change_color_profile re-decodes a document on this thread.
struct ColorProfileRemap final { ColorProfile profile; ColorProfileChange change; };
thread_local const ColorProfileRemap* active_color_remap{};
// Set only while convert_cmyk_profile re-decodes a document on this thread.
struct CmykProfileRemap final { std::shared_ptr<const CmykConverter> from, to; };
thread_local const CmykProfileRemap* active_cmyk_remap{};
std::optional<Color> decoded_color(std::string_view text) noexcept {
  auto color = parse_color_serialized(text);
  if (color && active_color_remap)
    color = color_to_profile(*color, active_color_remap->profile, active_color_remap->change);
  if (color && active_cmyk_remap && color_space_cmyk(color->space)) {
    Color linear;
    { const CmykConversionScope from(active_cmyk_remap->from); linear = color_in_space(*color, ColorSpace::linear_srgb); }
    const CmykConversionScope to(active_cmyk_remap->to);
    color = color_in_space(linear, ColorSpace::cmyk);
  }
  return color;
}
// A profile change re-decodes the document in memory. Runtime media resources are
// never serialized, so carry each image's loaded source over by its stable id;
// only colors changed, and the media loader will not retry a completed load.
void retain_runtime_image_sources(const Document& from, Document& to) {
  for (const auto& source : from.raster.images()) {
    auto* image = to.mutable_find<ImageIntent>(source.id);
    if (!image) continue;
    image->original = source.original;
    image->gltf_source = source.gltf_source;
    image->splat_source = source.splat_source;
    image->video_source = source.video_source;
    image->recording_source = source.recording_source;
    image->audio_source = source.audio_source;
    image->audio_pending = source.audio_pending;
    image->audio_error = source.audio_error;
  }
}
