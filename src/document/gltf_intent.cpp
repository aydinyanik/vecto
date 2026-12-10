#include "vecto/core/gltf_intent.hpp"
#include <cmath>
#include <vector>
namespace vecto::core {
namespace {
template<std::size_t I> void append_light_numbers(std::vector<GltfNumberSpec>& out) {
  const auto prefix="gltf.light."+std::to_string(I)+".";
#define NUMBER(field,label,low,high,step) out.push_back({prefix+#field,label,[](GltfReferenceIntent& v) noexcept -> double& {return v.lights[I].field;},[](const GltfReferenceIntent& v) noexcept -> const double& {return v.lights[I].field;},low,high,step})
  NUMBER(intensity,"Intensity",0,10000000,100);
  NUMBER(x,"X (m)",-1000000,1000000,.01); NUMBER(y,"Y (m)",-1000000,1000000,.01); NUMBER(z,"Z (m)",-1000000,1000000,.01);
  NUMBER(yaw,"Yaw",-1000000,1000000,1); NUMBER(pitch,"Pitch",-1000000,1000000,1);
  NUMBER(range,"Range (m)",.001,1000000,.1);
  NUMBER(inner_cone,"Inner Cone",0,89,1); NUMBER(outer_cone,"Outer Cone",.01,89.9,1);
#undef NUMBER
}
}
std::span<const GltfNumberSpec> gltf_number_specs() {
  static const auto values=[] {
    std::vector<GltfNumberSpec> out;
#define NUMBER(field,label,low,high,step) out.push_back({"gltf." #field,label,[](GltfReferenceIntent& v) noexcept -> double& {return v.field;},[](const GltfReferenceIntent& v) noexcept -> const double& {return v.field;},low,high,step})
    NUMBER(trim_start,"Source Start (s)",0,1000000,.01); NUMBER(trim_end,"Source End (s)",0,1000000,.01);
    NUMBER(timeline_offset,"Timeline Offset (s)",-1000000,1000000,.01);
    NUMBER(speed,"Speed (%)",-100000,100000,1); NUMBER(source_offset,"Source Offset (s)",-1000000,1000000,.01);
    NUMBER(source_time,"Source Time (s)",0,1000000,.01);
    NUMBER(shadow_softness,"Shadow Softness",0,10,.1);
    NUMBER(ground_size,"Ground Size (m)",.001,1000000,.1); NUMBER(ground_height,"Ground Height (m)",-1000000,1000000,.01);
#undef NUMBER
    append_light_numbers<0>(out);append_light_numbers<1>(out);append_light_numbers<2>(out);return out;
  }();return values;
}
std::span<const GltfBoolSpec> gltf_bool_specs() {
  static const std::array values{
#define FLAG(field,label) GltfBoolSpec{"gltf." #field,label,[](GltfReferenceIntent& v) noexcept -> bool& {return v.field;},[](const GltfReferenceIntent& v) noexcept -> const bool& {return v.field;}}
    FLAG(remap,"Time Remap"),FLAG(loop,"Loop"),FLAG(maps,"Material Maps"),FLAG(receive_shadows,"Receive Shadows"),FLAG(shadows,"Shadows"),FLAG(ground,"Ground"),
#undef FLAG
#define LIGHT(I) GltfBoolSpec{"gltf.light." #I ".enabled","Enabled",[](GltfReferenceIntent& v) noexcept -> bool& {return v.lights[I].enabled;},[](const GltfReferenceIntent& v) noexcept -> const bool& {return v.lights[I].enabled;}}
    LIGHT(0),LIGHT(1),LIGHT(2),
#undef LIGHT
    // Ray visibility (ray_visibility_intent.hpp), in its table's order.
#define VISIBILITY(I) GltfBoolSpec{std::string(kRayVisibilityFlags[I].gltf_id),std::string(kRayVisibilityFlags[I].label),[](GltfReferenceIntent& v) noexcept -> bool& {return v.visibility.*kRayVisibilityFlags[I].member;},[](const GltfReferenceIntent& v) noexcept -> const bool& {return v.visibility.*kRayVisibilityFlags[I].member;}}
    VISIBILITY(0),VISIBILITY(1),VISIBILITY(2),VISIBILITY(3),VISIBILITY(4),VISIBILITY(5),VISIBILITY(6)
#undef VISIBILITY
  };
  static_assert(kRayVisibilityFlagCount==7);
  return values;
}
std::span<const GltfIntegerSpec> gltf_integer_specs() {
  static const std::array values{
#define INDEX(field,label,low,high) GltfIntegerSpec{"gltf." #field,label,[](GltfReferenceIntent& v) noexcept -> std::int64_t& {return v.field;},[](const GltfReferenceIntent& v) noexcept -> const std::int64_t& {return v.field;},low,high}
    INDEX(scene,"Scene",0,9999),INDEX(clip,"Animation",-1,9999),INDEX(imported_camera,"Camera",-1,9999),
#undef INDEX
    GltfIntegerSpec{"gltf.display","Display",[](GltfReferenceIntent& v) noexcept -> std::int64_t& {return v.display;},[](const GltfReferenceIntent& v) noexcept -> const std::int64_t& {return v.display;},0,2,{"Shaded","Unlit","Wireframe"}},
#define LIGHT(I) GltfIntegerSpec{"gltf.light." #I ".type","Type",[](GltfReferenceIntent& v) noexcept -> std::int64_t& {return v.lights[I].type;},[](const GltfReferenceIntent& v) noexcept -> const std::int64_t& {return v.lights[I].type;},0,2,{"Directional","Point","Spot"}}
    LIGHT(0),LIGHT(1),LIGHT(2)
#undef LIGHT
  };return values;
}
std::span<const GltfColorSpec> gltf_color_specs() {
  static const std::array values{
    GltfColorSpec{"gltf.ground_color","Ground Color",[](GltfReferenceIntent& v) noexcept -> Color& {return v.ground_color;},[](const GltfReferenceIntent& v) noexcept -> const Color& {return v.ground_color;}},
#define LIGHT(I) GltfColorSpec{"gltf.light." #I ".color","Color",[](GltfReferenceIntent& v) noexcept -> Color& {return v.lights[I].color;},[](const GltfReferenceIntent& v) noexcept -> const Color& {return v.lights[I].color;}}
    LIGHT(0),LIGHT(1),LIGHT(2)
#undef LIGHT
  };return values;
}
bool valid_gltf_intent(const GltfReferenceIntent& value) noexcept {
  for(const auto& spec:gltf_number_specs()) {const double number=spec.read(value);if(!std::isfinite(number)||number<spec.minimum||number>spec.maximum)return false;}
  for(const auto& spec:gltf_integer_specs()) {const auto number=spec.read(value);if(number<spec.minimum||number>spec.maximum)return false;}
  for(const auto& spec:gltf_color_specs()) if(!valid_color(spec.read(value)))return false;
  return value.native_camera.empty() || is_uuid_v7(value.native_camera);
}
}
