void write_artboard_render_values(std::ostream& stream, const ArtboardRenderValues& artboard) {
#include "artboard_settings_encode.inc"
  stream << "\"width\":" << decimal(artboard.width) << ",\"height\":" << decimal(artboard.height)
         << ",\"background\":\"" << color_serialized(artboard.background)
         << "\",\"transparent_background\":" << (artboard.transparent_background ? "true" : "false")
         << ",\"timeline\":{\"fps\":" << decimal(artboard.timeline.fps)
         << ",\"start\":" << artboard.timeline.playback_start << ",\"end\":" << artboard.timeline.playback_end
         << ",\"shutter_angle\":" << decimal(artboard.timeline.shutter_angle) << "},\n"
         << "\"output_preset\":{\"version\":7,\"sizing\":\"" << output_sizing_name(artboard.output_preset.sizing)
         << "\",\"scale\":" << decimal(artboard.output_preset.scale)
         << ",\"exact_pixels\":" << artboard.output_preset.exact_pixels
         << ",\"format\":\"" << output_format_name(artboard.output_preset.format)
         << "\",\"jpeg_quality\":" << artboard.output_preset.jpeg_quality
         << ",\"png_compression_level\":" << artboard.output_preset.png_compression_level
         << ",\"bit_depth\":" << artboard.output_preset.bit_depth
         << ",\"exr_full_float\":" << (artboard.output_preset.exr_full_float ? "true" : "false")
         << ",\"exr_compression\":\"" << exr_compression_name(artboard.output_preset.exr_compression)
         << "\",\"exr_dwa_compression_level\":" << decimal(artboard.output_preset.exr_dwa_compression_level)
         << ",\"svg_raster_scale\":" << decimal(artboard.output_preset.svg_raster_scale)
         << ",\"pixel_snap\":\"" << pixel_snap_name(artboard.output_preset.pixel_snap)
         << "\",\"antialiasing\":" << (artboard.output_preset.antialiasing ? "true" : "false")
         << ",\"upscale\":" << artboard.output_preset.upscale
         << ",\"sprite_sheet\":" << (artboard.output_preset.sprite_sheet ? "true" : "false")
         << ",\"sprite_columns\":" << artboard.output_preset.sprite_columns
         << ",\"sprite_padding\":" << artboard.output_preset.sprite_padding;
  const auto& av1=artboard.output_preset.av1;
  stream << ",\"av1\":{\"container\":" << static_cast<unsigned>(av1.container)
         << ",\"rate_control\":" << static_cast<unsigned>(av1.rate_control)
         << ",\"quality\":" << av1.quality << ",\"bitrate_kbps\":" << av1.bitrate_kbps
         << ",\"speed\":" << av1.speed << ",\"bit_depth\":" << av1.bit_depth
         << ",\"chroma\":" << static_cast<unsigned>(av1.chroma)
         << ",\"keyframe_interval\":" << av1.keyframe_interval << ",\"lookahead\":" << av1.lookahead
         << ",\"tune\":" << static_cast<unsigned>(av1.tune)
         << ",\"adaptive_quantization\":" << av1.adaptive_quantization
         << ",\"tile_columns\":" << av1.tile_columns << ",\"tile_rows\":" << av1.tile_rows
         << ",\"threads\":" << av1.threads
         << ",\"row_multithreading\":" << (av1.row_multithreading ? "true" : "false")
         << ",\"error_resilient\":" << (av1.error_resilient ? "true" : "false") << "}";
  const auto& video=artboard.output_preset.ffmpeg;
  stream << ",\"ffmpeg\":{\"encoder\":\"" << escaped(video.encoder) << "\",\"codec\":\"" << escaped(video.codec)
         << "\",\"container\":\"" << escaped(video.container) << "\",\"bitrate_kbps\":" << video.bitrate_kbps << "}";
  const auto& pdf=artboard.output_preset.pdf;
  stream << ",\"pdf\":{\"color\":\"" << pdf_color_mode_name(pdf.color)
         << "\",\"standard\":\"" << pdf_standard_name(pdf.standard)
         << "\",\"pages\":\"" << pdf_page_layout_name(pdf.pages)
         << "\",\"allow_process_conversion\":" << (pdf.allow_process_conversion ? "true" : "false")
         << ",\"raster_ppi\":" << decimal(pdf.raster_ppi) << ",\"max_image_ppi\":" << decimal(pdf.max_image_ppi)
         << ",\"minimum_stroke_pt\":" << decimal(pdf.minimum_stroke_pt) << "}}";
}
void write_render_settings(std::ostream& stream, const ArtboardIntent& board) {
  stream << "\"render_settings\":[";
  bool comma{};
  for (const auto& setting : board.render_settings) {
    const auto& r = setting.request;
    stream << (comma ? "," : "") << "{\"id\":\"" << escaped(setting.id.text())
           << "\",\"name\":\"" << escaped(setting.name) << "\",\"batch_selected\":"
           << (setting.batch_selected ? "true" : "false") << ",\"request\":{\"frames\":"
           << static_cast<unsigned>(r.frames) << ",\"start\":" << r.start << ",\"end\":" << r.end
           << ",\"step\":" << r.step << ",\"directory\":\"" << escaped(r.directory)
           << "\",\"filename\":\"" << escaped(r.filename) << "\",\"collision\":"
           << static_cast<unsigned>(r.collision) << ",\"otio_sidecar\":" << (r.otio_sidecar?"true":"false");
    if (!r.channels.empty()) {
      stream << ",\"channels\":[";
      for (std::size_t i = 0; i < r.channels.size(); ++i) stream << (i ? "," : "") << '"' << escaped(r.channels[i]) << '"';
      stream << ']';
    }
    stream << "},\"inactive\":";
    if (setting.inactive) { stream << '{'; write_artboard_render_values(stream, *setting.inactive); stream << '}'; }
    else stream << "null";
    stream << '}'; comma = true;
  }
  stream << "]";
}
