  // Stored with the Stroke; presets are independent copies of this same intent.
  const auto write_brush_value = [&](const auto& value) {
    using T = std::remove_cvref_t<decltype(value)>;
    if constexpr (std::is_enum_v<T>) stream << '"' << stroke_animation_mode_name(value) << '"';
    else if constexpr (std::is_same_v<T, bool>) stream << (value ? "true" : "false");
    else stream << decimal(value);
  };
  // The brush fields and secondary color are fields of the entry record.
  const auto write_brush_art = [&](const std::vector<BrushArtShape>& art) {
  stream << '[';
  for (std::size_t i = 0; i < art.size(); ++i) {
    if (i) stream << ',';
    const auto& shape = art[i];
    stream << "{\"color\":\"" << color_serialized(shape.color) << "\",\"even_odd\":"
           << (shape.even_odd ? "true" : "false");
    if (shape.part != BrushTilePart::middle)
      stream << ",\"part\":\"" << (shape.part == BrushTilePart::start ? "start" : "end") << '"';
    if (shape.variant) stream << ",\"variant\":" << shape.variant;
    stream << ",\"contours\":[";
    for (std::size_t j = 0; j < shape.contours.size(); ++j) {
      if (j) stream << ',';
      stream << '[';
      for (std::size_t k = 0; k < shape.contours[j].size(); ++k) {
        if(k) stream << ',';
        const auto point=shape.contours[j][k];
        stream << '[' << decimal(point.x) << ',' << decimal(point.y) << ']';
      }
      stream << ']';
    }
    stream << "]}";
  }
  stream << ']';
  };
  stream << ",\"brush_art\":"; write_brush_art(entry.brush_art);
  // Default behavior is implied by absence; writing it bloats every plain Stroke/Fill.
  if (entry.brush_behavior.get() != BrushBehavior{}) {
  // Embedded images: name, dimensions and base64 of a lossless grayscale PNG,
  // encoded in parallel up front and reused from the content cache.
  {
    std::vector<const BrushTextureImage*> images;
    for (const auto& layer : entry.brush_behavior.get().textures) images.push_back(&layer.image);
    images.push_back(&entry.brush_behavior.get().tip_image);
    images.push_back(&entry.brush_behavior.get().dual_texture.image);
    images.push_back(&entry.brush_behavior.get().secondary.image);
    prepare_brush_image_png(images);
  }
  const auto write_png = [&](const BrushTextureImage& image) {
    stream << "\"name\":\"" << escaped(image.name) << "\",\"width\":" << image.width
           << ",\"height\":" << image.height << ",\"png\":\"";
    if (const auto png = brush_image_png_base64(image)) stream << *png;
    stream << '"';
  };
  stream << ",\"brush_behavior\":{\"textures\":[";
  for (std::size_t i = 0; i < entry.brush_behavior.get().textures.size(); ++i) {
    if (i) stream << ',';
    const auto& layer = entry.brush_behavior.get().textures[i];
    stream << "{\"id\":\"" << escaped(layer.id.text()) << "\",\"layer_name\":\"" << escaped(layer.name) << "\",";
    write_png(layer.image);
    stream << '}';
  }
  stream << ']';
  const auto write_image = [&](std::string_view key, const BrushTextureImage& image, const std::string* layer_name = nullptr) {
    stream << ",\"" << key << "\":{";
    if (layer_name) stream << "\"layer_name\":\"" << escaped(*layer_name) << "\",";
    write_png(image);
    stream << '}';
  };
  if (const auto& tip = entry.brush_behavior.get().tip_image; !tip.pixels.empty()) write_image("tip_image", tip);
  if (const auto& dual = entry.brush_behavior.get().dual_texture; !dual.image.pixels.empty() || dual.name != BrushTextureLayer{}.name)
    write_image("dual_texture", dual.image, &dual.name);
  const auto& secondary = entry.brush_behavior.get().secondary;
  stream << ",\"secondary\":{\"name\":\"" << escaped(secondary.name) << "\",\"tip\":";
  write_brush_value(secondary.tip); stream << ",\"texture\":"; write_brush_value(secondary.texture);
  stream << ",\"texture_amount\":" << decimal(secondary.texture_amount)
         << ",\"flattening\":" << decimal(secondary.flattening) << ",\"angle\":" << decimal(secondary.angle)
         << ",\"art\":"; write_brush_art(secondary.art);
  if (!secondary.image.pixels.empty()) write_image("image", secondary.image);
  // Curve points are profile point records; the other components keep their list.
  stream << "},\"curves\":[";
  bool first_curve=true;
  for_each_brush_mapping(entry.brush_behavior.get(),[&](const auto& prefix,const auto& mapping) {
    if(!first_curve)stream << ',';
    first_curve=false;
    stream << "[\"" << escaped(prefix) << "\",";
    const auto curve = brush_curve_profile(prefix, entry.id);
    write_profile(stream, document, owner, curve.pattern, curve.ids, mapping.curve, hint);
    stream << ']';
  });
  stream << "],\"values\":[";
  bool first_value = true;
  for_each_brush_component(entry.brush_behavior.get(), [&](const std::string& field, const BrushComponentValue& value) {
    if (field.find("curve.point.") != std::string::npos) return;
    if (!first_value) stream << ',';
    first_value = false;
    stream << "[\"" << escaped(field) << "\",";
    std::visit([&](const auto& v) {
      if constexpr (std::is_same_v<std::decay_t<decltype(v)>, std::string>) stream << '"' << escaped(v) << '"';
      else write_brush_value(v);
    }, value);
    stream << ']';
  });
  stream << "]}";
  }
