      } else if ((type == "image" || type == "video" || type == "gltf" || type == "splat") && schema >= 70.0) {
        ImageIntent value;
        std::string space; if (type == "gltf") value.gltf.emplace();
        if (type == "splat") value.splat.emplace();
        const auto* properties = node.member("properties");
        if (!read_common(node, value) || !read_children(node, value.children) ||
            !expect_kind(properties, Json::Kind::object, "Image properties", error) ||
            !read_number(*properties, "image.width", value.width, error) ||
            !read_number(*properties, "image.height", value.height, error) ||
            !read_string(node, "asset", value.asset, error) ||
            !read_string(node, "locator", value.locator, error) ||
            !read_string(node, "digest", value.digest, error) ||
            !read_string(node, "input_space", space, error) ||
            !read_string(node, "interpretation", value.interpretation, error)) return invalid(error);
        if (space == "srgb") value.input_space = ImageInputSpace::srgb;
        else if (space == "linear-srgb") value.input_space = ImageInputSpace::linear_srgb;
        else if (space != "automatic") return invalid("Unsupported image input space");
        if (node.member("alpha")) {
          std::string alpha;
          if (!read_string(node, "alpha", alpha, error)) return invalid(error);
          if (alpha == "straight") value.alpha = ImageAlpha::straight;
          else if (alpha == "premultiplied") value.alpha = ImageAlpha::premultiplied;
          else if (alpha == "ignore") value.alpha = ImageAlpha::ignore;
          else return invalid("Unsupported image alpha interpretation");
        }
        if (node.member("relative_path") && !read_bool(node, "relative_path", value.relative_path, error)) return invalid(error);
        if (node.member("embedded") && !read_bool(node, "embedded", value.embedded, error)) return invalid(error);
        if (node.member("streamed") && !read_bool(node, "streamed", value.streamed, error)) return invalid(error);
        if (node.member("material_texture") && !read_bool(node, "material_texture", value.material_texture, error))
          return invalid(error);
        // Image Source by Data Source (data-sources.md 6.4): absent in files before DATA-003.
        if (node.member("fit")) {
          std::string fit;
          if (!read_string(node, "fit", fit, error)) return invalid(error);
          // A fit mode of a newer version shows as Fit.
          value.fit = parse_image_fit(fit).value_or(ImageFit::fit);
        }
        if (node.member("field_assignments") &&
            !read_field_assignments(node.member("field_assignments"), value.field_assignments, value.id))
          return invalid(error);
        if (node.member("layer")) {
          double layer{};
          if (!read_number(node, "layer", layer, error)) return invalid(error);
          if (layer < 1 || layer > 65535 || layer != std::floor(layer)) return invalid("Invalid image source layer");
          value.layer = static_cast<std::uint32_t>(layer);
        }
        if (node.member("pass")) {
          if (!read_string(node, "pass", value.pass, error)) return invalid(error);
          if (!valid_image_pass_name(value.pass)) return invalid("Invalid image render pass");
        }
        if (value.splat) {
          static constexpr std::array<const char*, 3> kAxes{"x", "y", "z"};
          for (std::size_t axis = 0; axis < 3; ++axis) {
            if (!read_number(node, std::string("splat.robust_minimum_") + kAxes[axis], value.splat->robust_minimum[axis], error) ||
                !read_number(node, std::string("splat.robust_maximum_") + kAxes[axis], value.splat->robust_maximum[axis], error))
              return invalid(error);
          }
          double count{}, degree{}, lobes{};
          if (!read_number(node, "splat.count", count, error) || !read_number(node, "splat.sh_degree", degree, error) ||
              !read_number(node, "splat.lobes", lobes, error) ||
              !read_bool(node, "splat.antialiased", value.splat->antialiased, error))
            return invalid(error);
          if (count < 0 || count > 1e12 || count != std::floor(count) ||
              degree < 0 || degree > 4 || degree != std::floor(degree) ||
              lobes < 0 || lobes > 8 || lobes != std::floor(lobes))
            return invalid("Invalid Gaussian Splat source metadata");
          value.splat->lobes = static_cast<std::int64_t>(lobes);
          value.splat->splat_count = static_cast<std::uint64_t>(count);
          value.splat->sh_degree = static_cast<std::int64_t>(degree);
          if (node.member("splat.gltf_mesh")) {
            double mesh{}, primitive{};
            if (!read_number(node, "splat.gltf_mesh", mesh, error) ||
                !read_number(node, "splat.gltf_primitive", primitive, error))
              return invalid(error);
            if (mesh < 0 || mesh > 100000 || primitive < 0 || primitive > 10000 || mesh != std::floor(mesh) ||
                primitive != std::floor(primitive))
              return invalid("Invalid Gaussian Splat glTF binding");
            value.splat->gltf_mesh = static_cast<std::int64_t>(mesh);
            value.splat->gltf_primitive = static_cast<std::int64_t>(primitive);
          }
          if (node.member("splat.deleted")) {
            std::string deleted;
            if (!read_string(node, "splat.deleted", deleted, error)) return invalid(error);
            const auto mask = SplatPointMask::decode(deleted);
            if (!mask) return invalid("Invalid Gaussian Splat deleted points");
            value.splat->deleted = *mask;
          }
          if (node.member("splat.fields") &&
              !read_field_assignments(node.member("splat.fields"), value.splat->fields, value.id))
            return invalid(error);
        }
        if (type == "video") {
          value.video.emplace();
          if (node.member("video.has_audio") && !read_bool(node, "video.has_audio", value.video->has_audio, error)) return invalid(error);
          if (node.member("video.embedded_audio") && !read_bool(node, "video.embedded_audio", value.video->embedded_audio, error)) return invalid(error);
          if (!read_editorial(node, value.video->editorial, error) || !read_audio_probes(node, value.audio_probes, error)) return invalid(error);
          if (!read_number(node, "video.duration", value.video->duration_seconds, error) ||
              !read_number(node, "video.fps", value.video->frames_per_second, error) ||
              !read_number(node, "video.start", value.video->start_seconds, error) ||
              !read_number(node, "video.in", value.video->source_in, error) ||
              !read_number(node, "video.out", value.video->source_out, error) ||
              !read_string(node, "video.take", value.video->take_id, error) ||
              !read_string(node, "video.input_digest", value.video->input_digest, error) ||
              !read_bool(node, "video.cursor_baked", value.video->cursor_baked, error)) return invalid(error);
        }
        if (!valid_image(value)) return invalid("Invalid linked image/video intent: " + error);
        decoded.append(decoded.images_, std::move(value));
