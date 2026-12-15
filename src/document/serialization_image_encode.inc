  for (const auto& image : document.images_) {
    write_common(image.gltf ? "gltf" : image.splat ? "splat" : image.video ? "video" : "image", image);
    stream << ",\n        \"image.width\":" << decimal(image.width)
           << ",\n        \"image.height\":" << decimal(image.height);
    write_children(image.children);
    stream << "],\n      \"asset\":\"" << escaped(image.asset.text())
           << "\",\n      \"locator\":\"" << escaped(image.locator)
           << "\",\n      \"digest\":\"" << escaped(image.digest)
           << "\",\n      \"relative_path\":" << (image.relative_path ? "true" : "false");
    if (image.embedded) stream << ",\n      \"embedded\": true";
    if (image.material_texture) stream << ",\n      \"material_texture\": true";
    if (image.layer) stream << ",\n      \"layer\":" << image.layer;
    if (!image.pass.empty()) stream << ",\n      \"pass\":\"" << escaped(image.pass) << "\"";
    if (image.streamed) stream << ",\n      \"streamed\": true";
    if (image.fit != ImageFit::fit) stream << ",\n      \"fit\":\"" << image_fit_name(image.fit) << "\"";
    if (!image.field_assignments.empty()) {
      stream << ",\n      \"field_assignments\": ";
      write_field_assignments(stream, document, image.id, image.field_assignments);
    }
    stream << ",\n      \"input_space\":\""
           << (image.input_space == ImageInputSpace::srgb ? "srgb" :
               image.input_space == ImageInputSpace::linear_srgb ? "linear-srgb" : "automatic")
           << "\",\n      \"interpretation\":\"" << escaped(image.interpretation) << "\"";
    if (image.alpha != ImageAlpha::automatic)
      stream << ",\n      \"alpha\":\"" << (image.alpha == ImageAlpha::straight ? "straight" :
                 image.alpha == ImageAlpha::premultiplied ? "premultiplied" : "ignore") << "\"";
    if (image.splat) {
      // Last decoded revision's facts (source metadata, not authored properties).
      static constexpr std::array<const char*, 3> kAxes{"x", "y", "z"};
      for (std::size_t axis = 0; axis < 3; ++axis) {
        stream << ",\n      \"splat.robust_minimum_" << kAxes[axis] << "\":" << decimal(image.splat->robust_minimum[axis])
               << ",\n      \"splat.robust_maximum_" << kAxes[axis] << "\":" << decimal(image.splat->robust_maximum[axis]);
      }
      stream << ",\n      \"splat.count\":" << image.splat->splat_count
             << ",\n      \"splat.sh_degree\":" << image.splat->sh_degree
             << ",\n      \"splat.lobes\":" << image.splat->lobes
             << ",\n      \"splat.antialiased\":" << (image.splat->antialiased ? "true" : "false");
      if (!image.splat->deleted.empty())
        stream << ",\n      \"splat.deleted\":\"" << image.splat->deleted.encode() << "\"";
      if (image.splat->gltf_mesh >= 0)
        stream << ",\n      \"splat.gltf_mesh\":" << image.splat->gltf_mesh
               << ",\n      \"splat.gltf_primitive\":" << image.splat->gltf_primitive;
      if (!image.splat->fields.empty()) {
        stream << ",\n      \"splat.fields\": ";
        write_field_assignments(stream, document, image.id, image.splat->fields);
      }
    }
    if (image.video)
      stream << ",\n      \"video.duration\":" << decimal(image.video->duration_seconds)
             << ",\n      \"video.fps\":" << decimal(image.video->frames_per_second)
             << ",\n      \"video.start\":" << decimal(image.video->start_seconds)
             << ",\n      \"video.in\":" << decimal(image.video->source_in)
             << ",\n      \"video.out\":" << decimal(image.video->source_out)
             << ",\n      \"video.take\":\"" << escaped(image.video->take_id)
             << "\",\n      \"video.input_digest\":\"" << escaped(image.video->input_digest)
             << "\",\n      \"video.cursor_baked\":" << (image.video->cursor_baked ? "true" : "false");
    if (image.video && image.video->has_audio) stream << ",\n      \"video.has_audio\":true";
    if (image.video && !image.video->embedded_audio) stream << ",\n      \"video.embedded_audio\":false";
    if (image.video && image.video->editorial) write_editorial(stream, *image.video->editorial);
    if (image.video) write_audio_probes(stream, image.audio_probes, escaped);
    stream << "\n    }";
    emitted_node = true;
  }
