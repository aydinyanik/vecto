bool decode_pdf_settings(const Json& json, PdfSettings& value, std::string& error) {
  const auto* pdf=json.member("pdf");
  if(!expect_kind(pdf,Json::Kind::object,"pdf",error)) return false;
  std::string color,standard,pages;
  if(!read_string(*pdf,"color",color,error) || !read_string(*pdf,"standard",standard,error) ||
      !read_string(*pdf,"pages",pages,error) ||
      !read_bool(*pdf,"allow_process_conversion",value.allow_process_conversion,error) ||
      !read_number(*pdf,"raster_ppi",value.raster_ppi,error) ||
      !read_number(*pdf,"max_image_ppi",value.max_image_ppi,error) ||
      !read_number(*pdf,"minimum_stroke_pt",value.minimum_stroke_pt,error)) return false;
  if(color=="rgb") value.color=PdfColorMode::rgb;
  else if(color=="cmyk") value.color=PdfColorMode::cmyk;
  else if(color=="cmyk_process") value.color=PdfColorMode::cmyk_process;
  else { error="unknown PDF color mode"; return false; }
  if(standard=="none") value.standard=PdfStandard::none;
  else if(standard=="pdf_x4") value.standard=PdfStandard::pdf_x4;
  else { error="unknown PDF standard"; return false; }
  if(pages=="combined") value.pages=PdfPageLayout::combined;
  else if(pages=="separate") value.pages=PdfPageLayout::separate;
  else { error="unknown PDF page layout"; return false; }
  return true;
}
bool read_output_preset(const Json* json, ArtboardIntent& board, std::string& error, bool legacy_background) {
  double version{}, pixels{};
  std::string sizing, background;
  RasterExportPreset value;
  if (!expect_kind(json, Json::Kind::object, "output_preset", error) ||
      !read_number(*json, "version", version, error) || (version != 1 && version != 2 && version != 3 && version != 4 && version != 6 && version != 7) ||
      !read_string(*json, "sizing", sizing, error) ||
      !read_number(*json, "scale", value.scale, error) ||
      !read_number(*json, "exact_pixels", pixels, error) ||
      (version < 3 && !read_string(*json, "background", background, error)) ||
      pixels < 1 || pixels > 16384 || std::floor(pixels) != pixels) {
    if (error.empty()) error = "output preset version or pixel count is invalid";
    return false;
  }
  if (sizing == "scale") value.sizing = OutputSizing::scale;
  else if (sizing == "exact-width") value.sizing = OutputSizing::exact_width;
  else if (sizing == "exact-height") value.sizing = OutputSizing::exact_height;
  else { error = "unknown output sizing mode"; return false; }
  if(!legacy_background && version<3) { error="artboard-owned backgrounds require output preset version 3 or later"; return false; }
  if(version>=3) {
    if(json->member("background") || json->member("custom_background")) {
      error="background settings belong to the artboard, not output_preset"; return false;
    }
  } else if (background == "artboard") value.background = OutputBackground::artboard;
  else if (background == "transparent") value.background = OutputBackground::transparent;
  else if (version == 2 && background == "custom") value.background = OutputBackground::custom;
  else { error = "unknown output background"; return false; }
  if (version >= 2) {
    std::string format, color;
    double quality{};
    if (!read_string(*json,"format",format,error) ||
        (version == 2 && !read_string(*json,"custom_background",color,error)) ||
        !read_number(*json,"jpeg_quality",quality,error) ||
        !read_bool(*json,"exr_full_float",value.exr_full_float,error) ||
        quality < 1 || quality > 100 || std::floor(quality) != quality) {
      if (error.empty()) error = "invalid output codec settings";
      return false;
    }
    if (format == "png") value.format = OutputFormat::png;
    else if (format == "jpeg") value.format = OutputFormat::jpeg;
    else if (format == "exr") value.format = OutputFormat::exr;
    else if (format == "svg") value.format = OutputFormat::svg;
    else if (format == "av1" && version >= 6) value.format = OutputFormat::av1;
    else if (format == "tiff" && version >= 6) value.format = OutputFormat::tiff;
    else if (format == "ffmpeg" && version >= 6) value.format = OutputFormat::ffmpeg;
    else if (format == "pdf" && version == 7) value.format = OutputFormat::pdf;
    else { error = "unknown output format"; return false; }
    if(version==2) {
      const auto parsed = decoded_color(color);
      if (!parsed) { error = "invalid output background color"; return false; }
      value.custom_background = *parsed;
    }
    value.jpeg_quality = static_cast<std::uint32_t>(quality);
  }
  if(version>=4) {
    std::string compression;
    double png_level{},dwa_level{};
    if(!read_number(*json,"png_compression_level",png_level,error) ||
        !read_string(*json,"exr_compression",compression,error) ||
        !read_number(*json,"exr_dwa_compression_level",dwa_level,error) ||
        !read_number(*json,"svg_raster_scale",value.svg_raster_scale,error) ||
        png_level<0 || png_level>9 || std::floor(png_level)!=png_level) {
      if(error.empty()) error="invalid output compression settings";
      return false;
    }
    if(compression=="none") value.exr_compression=ExrCompression::none;
    else if(compression=="rle") value.exr_compression=ExrCompression::rle;
    else if(compression=="zip") value.exr_compression=ExrCompression::zip;
    else if(compression=="zips") value.exr_compression=ExrCompression::zips;
    else if(compression=="piz") value.exr_compression=ExrCompression::piz;
    else if(compression=="pxr24") value.exr_compression=ExrCompression::pxr24;
    else if(compression=="b44") value.exr_compression=ExrCompression::b44;
    else if(compression=="b44a") value.exr_compression=ExrCompression::b44a;
    else if(compression=="dwaa") value.exr_compression=ExrCompression::dwaa;
    else if(compression=="dwab") value.exr_compression=ExrCompression::dwab;
    else { error="unknown EXR compression mode"; return false; }
    value.png_compression_level=static_cast<std::uint32_t>(png_level);
    // Optional: presets without a bit depth deliver 8-bit PNG.
    if(json->member("bit_depth")) {
      double depth{};
      if(!read_number(*json,"bit_depth",depth,error) || (depth!=8 && depth!=16)) {
        if(error.empty()) error="invalid output bit depth";
        return false;
      }
      value.bit_depth=static_cast<std::uint32_t>(depth);
    }
    value.exr_dwa_compression_level=dwa_level;
  }
  // Optional pixel-art output fields (OUTPUT-005); absent members keep the defaults.
  if(json->member("pixel_snap")) {
    std::string snap;
    if(!read_string(*json,"pixel_snap",snap,error)) return false;
    if(snap=="off") value.pixel_snap=PixelSnap::off;
    else if(snap=="groups") value.pixel_snap=PixelSnap::groups;
    else if(snap=="objects") value.pixel_snap=PixelSnap::objects;
    else { error="unknown pixel snap mode"; return false; }
  }
  if(json->member("antialiasing") && !read_bool(*json,"antialiasing",value.antialiasing,error)) return false;
  if(json->member("upscale")) {
    double upscale{};
    if(!read_number(*json,"upscale",upscale,error) || !std::isfinite(upscale) || upscale<1 ||
        upscale>kMaximumOutputUpscale || std::floor(upscale)!=upscale) {
      if(error.empty()) error="invalid output upscale";
      return false;
    }
    value.upscale=static_cast<std::uint32_t>(upscale);
  }
  // Optional sprite-sheet fields (OUTPUT-006).
  if(json->member("sprite_sheet") && !read_bool(*json,"sprite_sheet",value.sprite_sheet,error)) return false;
  const auto whole=[&](const char* name,std::uint32_t maximum,std::uint32_t& field) {
    if(!json->member(name)) return true;
    double number{};
    if(!read_number(*json,name,number,error) || !std::isfinite(number) || number<0 || number>maximum ||
        std::floor(number)!=number) {
      if(error.empty()) error="invalid sprite sheet layout";
      return false;
    }
    field=static_cast<std::uint32_t>(number);
    return true;
  };
  if(!whole("sprite_columns",kMaximumSpriteColumns,value.sprite_columns) ||
      !whole("sprite_padding",kMaximumSpritePadding,value.sprite_padding)) return false;
  if(version>=6) {
    const auto* av1=json->member("av1");
    if(!expect_kind(av1,Json::Kind::object,"av1",error)) return false;
    const auto number=[&](const char* name,auto& field) {
      double n{};
      if(!read_number(*av1,name,n,error) || !std::isfinite(n) || n<0 || n>1000000 || std::floor(n)!=n) {
        if(error.empty()) error="invalid AV1 setting";
        return false;
      }
      field=static_cast<std::remove_reference_t<decltype(field)>>(static_cast<unsigned>(n)); return true;
    };
    auto& v=value.av1;
    if(!number("container",v.container) || !number("rate_control",v.rate_control) ||
        !number("quality",v.quality) || !number("bitrate_kbps",v.bitrate_kbps) ||
        !number("speed",v.speed) || !number("bit_depth",v.bit_depth) || !number("chroma",v.chroma) ||
        !number("keyframe_interval",v.keyframe_interval) || !number("lookahead",v.lookahead) ||
        !number("tune",v.tune) || !number("adaptive_quantization",v.adaptive_quantization) ||
        !number("tile_columns",v.tile_columns) || !number("tile_rows",v.tile_rows) || !number("threads",v.threads) ||
        !read_bool(*av1,"row_multithreading",v.row_multithreading,error) ||
        !read_bool(*av1,"error_resilient",v.error_resilient,error)) return false;
    const auto* video=json->member("ffmpeg"); double bitrate{};
    if(!expect_kind(video,Json::Kind::object,"ffmpeg",error) ||
        !read_string(*video,"encoder",value.ffmpeg.encoder,error) ||
        !read_string(*video,"codec",value.ffmpeg.codec,error) ||
        !read_string(*video,"container",value.ffmpeg.container,error) ||
        !read_number(*video,"bitrate_kbps",bitrate,error) || !std::isfinite(bitrate) ||
        bitrate<1 || bitrate>1000000 || std::floor(bitrate)!=bitrate) {
      if(error.empty()) error="invalid FFmpeg video settings";
      return false;
    }
    value.ffmpeg.bitrate_kbps=static_cast<std::uint32_t>(bitrate);
  }
  if(version==7 && !decode_pdf_settings(*json,value.pdf,error)) return false;
  value.exact_pixels = static_cast<std::uint32_t>(pixels);
  const auto mode=value.background;
  const auto color=value.custom_background;
  value.background=OutputBackground::artboard; value.custom_background=Color{255,255,255,255};
  if (!valid_output_preset(value)) { error = "invalid or noncanonical output preset"; return false; }
  board.output_preset=value;
  if(legacy_background && version<3) { // Only v1/v2 presets carried a background to migrate.
    board.transparent_background=mode==OutputBackground::transparent;
    if(mode==OutputBackground::custom) board.background=color;
  }
  return true;
}
