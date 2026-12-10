      // The brush fields and secondary color are fields of the entry record.
      const auto read_brush_art = [&](const Json* art, std::vector<BrushArtShape>& output) {
        if (!art) return true;
        if (art->kind != Json::Kind::array || art->array.size() > 128) return false;
        std::size_t count{};
        for (const auto& shape : art->array) {
          BrushArtShape value;
          std::string color_text;
          if (!read_string(shape, "color", color_text, error)) return false;
          const auto color = decoded_color(color_text);
          const auto* contours = shape.member("contours");
          const auto* even_odd = shape.member("even_odd");
          if (!color || !contours || contours->kind != Json::Kind::array ||
              contours->array.size() > 4096 || !even_odd || even_odd->kind != Json::Kind::boolean) return false;
          value.color = *color;
          value.even_odd = even_odd->boolean;
          if (const auto* part = shape.member("part")) {
            if (part->kind != Json::Kind::string || (part->string != "start" && part->string != "end")) return false;
            value.part = part->string == "start" ? BrushTilePart::start : BrushTilePart::end;
          }
          if (const auto* variant = shape.member("variant")) {
            if (variant->kind != Json::Kind::number || variant->number < 0 || variant->number >= 128 ||
                variant->number != std::floor(variant->number)) return false;
            value.variant = static_cast<std::uint32_t>(variant->number);
          }
          for (const auto& points : contours->array) {
            if (points.kind != Json::Kind::array) return false;
            count += points.array.size();
            if (count > 16384) return false;
            std::vector<Point> contour;
            for (const auto& point : points.array) {
              if (point.kind != Json::Kind::array || point.array.size() != 2 ||
                  point.array[0].kind != Json::Kind::number || point.array[1].kind != Json::Kind::number) return false;
              contour.push_back({point.array[0].number, point.array[1].number});
            }
            value.contours.push_back(std::move(contour));
          }
          output.push_back(std::move(value));
        }
        return true;
      };
      if (!read_brush_art(json.member("brush_art"), entry.brush_art)) return false;
#include "serialization_brush_behavior_decode.inc"
