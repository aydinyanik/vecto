      } else if (type == "paint-layer" && schema >= 146.0) {
        PaintLayerIntent value;
        std::string format;
        const auto* properties = node.member("properties");
        if (!read_common(node, value) || !read_children(node, value.children) ||
            !expect_kind(properties, Json::Kind::object, "Paint Layer properties", error) ||
            !read_number(*properties, "paint.density", value.density, error) ||
            !read_string(*properties, "paint.format", format, error)) return invalid(error);
        if (properties->member("paint.resampling")) {
          std::string resampling;
          if (!read_string(*properties, "paint.resampling", resampling, error)) return invalid(error);
          const auto found = std::ranges::find(kPaintResamplingNames, resampling, &std::pair<PaintResampling, std::string_view>::second);
          if (found == kPaintResamplingNames.end()) return invalid("Unsupported Paint Layer resampling");
          value.resampling = found->first;
        }
        if (format == "rgba16f") value.format = PaintPixelFormat::rgba16f;
        else if (format != "rgba8") return invalid("Unsupported Paint Layer pixel format");
        const auto* tiles = node.member("tiles");
        if (!tiles || tiles->kind != Json::Kind::array || tiles->array.size() > kMaximumPaintTiles)
          return invalid("invalid Paint Layer tiles");
        // Inline tiles decompress as they are read: bound the decoded Paint total of
        // this scene (and any enclosing preset documents) first, as resources do.
        const auto* inline_indexed = node.member("indexed");
        const auto* inline_index_tiles = inline_indexed && inline_indexed->kind == Json::Kind::object
            ? inline_indexed->member("tiles") : nullptr;
        std::uint64_t inline_paint = std::uint64_t(tiles->array.size()) * kPaintTilePixels *
            (value.format == PaintPixelFormat::rgba16f ? 8U : 4U);
        if (inline_index_tiles && inline_index_tiles->kind == Json::Kind::array)
          inline_paint += std::uint64_t(inline_index_tiles->array.size()) * kPaintTilePixels * 3U;
        for (const auto& prior : decoded.paint_layers_) inline_paint += project_storage::decoded_paint_bytes(prior);
        if (!project_storage::decoded_paint_fits(inline_paint))
          return invalid("Paint layers need more memory than this computer allows");
        for (const auto& encoded : tiles->array) {
          double x{}, y{};
          std::string pixels;
          if (!read_number(encoded, "x", x, error) || !read_number(encoded, "y", y, error) ||
              !read_string(encoded, "pixels", pixels, error)) return invalid(error);
          const auto integral = [](double v) {
            return std::isfinite(v) && std::floor(v) == v && std::abs(v) < kPaintTileCoordinateLimit;
          };
          if (!integral(x) || !integral(y)) return invalid("invalid Paint Layer tile");
          auto tile = paint_layer_tile_from_base64(value.format, pixels);
          if (!tile) return invalid("invalid Paint Layer tile pixels");
          if (!value.tiles.emplace(PaintTileKey{std::int32_t(x), std::int32_t(y)},
                                   std::make_shared<const PaintTile>(std::move(*tile))).second)
            return invalid("duplicate Paint Layer tile");
        }
        if (const auto* indexed = node.member("indexed")) {
          // Indexed Color: entry colors store once every record is appended.
          const auto* entries = indexed->kind == Json::Kind::object ? indexed->member("entries") : nullptr;
          const auto* index_tiles = indexed->kind == Json::Kind::object ? indexed->member("tiles") : nullptr;
          if (!entries || entries->kind != Json::Kind::array || !index_tiles || index_tiles->kind != Json::Kind::array ||
              entries->array.size() > kMaximumPaintColorEntries || index_tiles->array.size() > kMaximumPaintTiles)
            return invalid("invalid Indexed Color");
          auto& colors = value.indexed.emplace();
          for (const auto& encoded : entries->array) {
            PaintColorEntry entry;
            if (!read_string(encoded, "id", entry.id, error)) return invalid(error);
            records.push_back({AuthoredRecord::paint_index_entry, value.id, {entry.id}, &encoded});
            colors.entries.push_back(entry);
          }
          for (const auto& encoded : index_tiles->array) {
            double x{}, y{};
            std::string pixels;
            if (!read_number(encoded, "x", x, error) || !read_number(encoded, "y", y, error) ||
                !read_string(encoded, "index", pixels, error)) return invalid(error);
            auto tile = paint_index_tile_from_base64(pixels);
            if (!tile || !std::isfinite(x) || !std::isfinite(y) || std::floor(x) != x || std::floor(y) != y ||
                std::abs(x) >= kPaintTileCoordinateLimit || std::abs(y) >= kPaintTileCoordinateLimit ||
                !colors.tiles.emplace(PaintTileKey{std::int32_t(x), std::int32_t(y)},
                                      std::make_shared<const PaintIndexTile>(std::move(*tile))).second)
              return invalid("invalid Indexed Color tile");
          }
        }
        if (!valid_paint_layer(value)) return invalid("Invalid Paint Layer intent");
        decoded.append(decoded.paint_layers_, std::move(value));
