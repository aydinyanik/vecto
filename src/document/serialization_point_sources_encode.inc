  for (const auto& cloud : document.point_clouds_) {
    write_common("point-cloud", cloud);
    write_children(cloud.children);
    stream << "]"
           << ",\n      \"points\": [";
    for (std::size_t index = 0; index < cloud.points.size(); ++index) {
      if (index) stream << ',';
      const auto& point = cloud.points[index];
      stream << "{\"id\":\"" << escaped(point.id.text())
             << "\",\"point_id\":" << point.point_id.value()
             << ",\"position\":[" << decimal(point.position.x) << ','
             << decimal(point.position.y) << "],\"rotation\":"
             << decimal(point.rotation) << ",\"value\":"
             << decimal(point.value)
             << ",\"scale\":[" << decimal(point.scale.x) << ',' << decimal(point.scale.y) << ']'
             << ",\"opacity\":" << decimal(point.opacity) << ",\"color\":\"" << color_serialized(point.color)
             << "\",\"hue\":" << decimal(point.hue) << ",\"saturation\":" << decimal(point.saturation)
             << ",\"lightness\":" << decimal(point.lightness) << ",\"linear\":";
      if(point.linear)stream << '[' << decimal((*point.linear)[0]) << ',' << decimal((*point.linear)[1]) << ','
          << decimal((*point.linear)[2]) << ',' << decimal((*point.linear)[3]) << ']';
      else stream << "null";
      stream << '}';
    }
    stream << "],\n      \"effector_assignments\": ";
    write_effector_assignments(stream,document,cloud.id,cloud.effectors);
    stream << "\n    }";
    emitted_node = true;
  }
  for (const auto& p : document.point_generators_) {
    write_common("point-generator",p);
    const auto& generate=p;
    stream
#include "serialization_cloner_encode.inc"
      ;
    write_children(p.children);
    stream << "]"
           << ",\n      \"effector_assignments\": ";
    write_effector_assignments(stream,document,p.id,p.effectors);
    stream << "\n    }";emitted_node=true;
  }
