      } else if (type == "point-cloud") {
        PointCloudIntent value;
        if (!read_common(node, value) || !read_children(node, value.children))
          return invalid(error);
        const auto* points = node.member("points");
        if (!expect_kind(points, Json::Kind::array, "Point Cloud points", error) ||
            points->array.size() > kMaximumPointCloudPoints)
          return invalid(error);
        std::unordered_set<std::uint32_t> point_ids;
        for (const auto& encoded : points->array) {
          PointCloudPoint point;
          double point_id{};
          if (!read_number(encoded, "point_id", point_id, error) ||
              !std::isfinite(point_id) || point_id < 0 || point_id > UINT32_MAX ||
              std::floor(point_id) != point_id ||
              !point_ids.insert(static_cast<std::uint32_t>(point_id)).second)
            return invalid("Point Cloud Point ID must be a unique non-negative integer");
          point.point_id = static_cast<std::uint32_t>(point_id);
          const auto* position = encoded.member("position");
          if (encoded.kind != Json::Kind::object ||
              !read_string(encoded, "id", point.id, error) ||
              !is_uuid_v7(point.id.text()) ||
              !identities.insert(point.id.text()).second ||
              !expect_kind(position, Json::Kind::array,
                           "Point Cloud point position", error) ||
              position->array.size() != 2 ||
              position->array[0].kind != Json::Kind::number ||
              position->array[1].kind != Json::Kind::number ||
              !read_number(encoded, "rotation", point.rotation, error) ||
              !read_number(encoded, "value", point.value, error))
            return invalid(error.empty() ? "Point Cloud point is invalid" : error);
          point.position = {position->array[0].number, position->array[1].number};
          if(schema>=73) {
            const auto* scale=encoded.member("scale");const auto* linear=encoded.member("linear");std::string color;
            if(!expect_kind(scale,Json::Kind::array,"point scale",error)||scale->array.size()!=2||
               scale->array[0].kind!=Json::Kind::number||scale->array[1].kind!=Json::Kind::number||
               !read_number(encoded,"opacity",point.opacity,error)||!read_string(encoded,"color",color,error)||
               !read_number(encoded,"hue",point.hue,error)||!read_number(encoded,"saturation",point.saturation,error)||
               !read_number(encoded,"lightness",point.lightness,error)||!linear)return invalid(error);
            const auto parsed=decoded_color(color);if(!parsed)return invalid("Invalid point color");point.color=*parsed;
            point.scale={scale->array[0].number,scale->array[1].number};
            if(linear->kind==Json::Kind::array) {
              if(linear->array.size()!=4)return invalid("Invalid point linear transform");
              std::array<double,4> m{};for(std::size_t i=0;i<4;++i){if(linear->array[i].kind!=Json::Kind::number)return invalid("Invalid point matrix");m[i]=linear->array[i].number;}point.linear=m;
            } else if(linear->kind!=Json::Kind::null)return invalid("Invalid point matrix");
          }
          value.points.push_back(std::move(point));
        }
        if (schema >= 72.0 && !read_effector_assignments(node.member("effector_assignments"),value.effectors,value.id)) return invalid(error);
        decoded.append(decoded.point_clouds_, std::move(value));
      } else if (type == "point-generator" && schema >= 73.0) {
        PointGeneratorIntent value;
        if(!read_common(node,value)||!read_children(node,value.children))return invalid(error);
        const auto* properties=node.member("properties");
        if(!read_effector_assignments(node.member("effector_assignments"),value.effectors,value.id))return invalid(error);
#include "serialization_cloner_decode.inc"
        decoded.append(decoded.point_generators_, std::move(value));
