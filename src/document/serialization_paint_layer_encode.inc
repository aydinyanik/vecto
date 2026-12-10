  for (const auto& layer : document.paint_layers_) {
    write_common("paint-layer", layer);
    stream << ",\n        \"paint.density\":" << decimal(layer.density)
           << ",\n        \"paint.format\":\"" << (layer.format == PaintPixelFormat::rgba16f ? "rgba16f" : "rgba8") << '"'
           << ",\n        \"paint.resampling\":\"" << [&] {
                for (const auto& [mode, name] : kPaintResamplingNames) if (mode == layer.resampling) return name;
                return std::string_view{"bilinear"};
              }() << '"';
    write_children(layer.children);
    stream << "]" << ",\n      \"tiles\": [";
    bool first_tile = true;
    for (const auto& [key, tile] : layer.tiles) {
      stream << (first_tile ? "" : ",") << "\n        {\"x\":" << key.x << ",\"y\":" << key.y
             << ",\"pixels\":\"" << paint_layer_tile_base64(*tile) << "\"}";
      first_tile = false;
    }
    stream << "]";
    if (layer.indexed) {
      // Indexed Color: each entry's color is a field of its record.
      stream << ",\n      \"indexed\": {\"entries\": [";
      for (std::size_t i = 0; i < layer.indexed->entries.size(); ++i) {
        const auto& entry = layer.indexed->entries[i];
        stream << (i ? "," : "") << "{\"id\":\"" << entry.id.text() << '"';
        bool first = false;
        write_authored_record(stream, document, AuthoredRecord::paint_index_entry, layer.id, {entry.id}, ",", first);
        stream << '}';
      }
      stream << "], \"tiles\": [";
      bool first_index = true;
      for (const auto& [key, tile] : layer.indexed->tiles) {
        stream << (first_index ? "" : ",") << "\n        {\"x\":" << key.x << ",\"y\":" << key.y
               << ",\"index\":\"" << paint_index_tile_base64(*tile) << "\"}";
        first_index = false;
      }
      stream << "]}";
    }
    stream << "\n    }";
    emitted_node = true;
  }
