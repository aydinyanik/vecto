// FIELD(address, member, edit-present, edit-value, minimum, maximum, SDF-only)
FIELD("type", type, p.type, *p.type, 0, 1, false)
FIELD("ramp_offset", ramp_offset, p.ramp_offset, *p.ramp_offset, -1000000, 1000000, false)
FIELD("ramp_scale", ramp_scale, p.ramp_scale, *p.ramp_scale, 0.001, 1000, false)
FIELD("ramp_pivot", ramp_pivot, p.ramp_pivot, *p.ramp_pivot, -1000000, 1000000, false)
FIELD("index_spacing", index_spacing, p.index_spacing, *p.index_spacing, 0, 1, false)
FIELD("index_reverse", index_reverse, p.index_reverse, *p.index_reverse, 0, 1, false)
FIELD("mapping_space", mapping_space, p.mapping_space, *p.mapping_space, 0, 1, false)
#include "material_mapping_fields.inc"
FIELD("distance", distance, p.distance, *p.distance, 0.000001, 1000000, true)
FIELD("sdf_offset.x", sdf_offset.x, p.sdf_offset || p.sdf_offset_x, p.sdf_offset_x.value_or(p.sdf_offset.value_or(m.sdf_offset).x), -1000000, 1000000, true)
FIELD("sdf_offset.y", sdf_offset.y, p.sdf_offset || p.sdf_offset_y, p.sdf_offset_y.value_or(p.sdf_offset.value_or(m.sdf_offset).y), -1000000, 1000000, true)
FIELD("sdf_rotation", sdf_rotation, p.sdf_rotation, *p.sdf_rotation, -1000000, 1000000, true)
FIELD("sdf_scale.x", sdf_scale.x, p.sdf_scale || p.sdf_scale_x, p.sdf_scale_x.value_or(p.sdf_scale.value_or(m.sdf_scale).x), 0.000001, 1000000, true)
FIELD("sdf_scale.y", sdf_scale.y, p.sdf_scale || p.sdf_scale_y, p.sdf_scale_y.value_or(p.sdf_scale.value_or(m.sdf_scale).y), 0.000001, 1000000, true)
FIELD("sdf_pivot", sdf_pivot, p.sdf_pivot, *p.sdf_pivot, 0, 1, true)
FIELD("sdf_pivot_offset.x", sdf_pivot_offset.x, p.sdf_pivot_offset || p.sdf_pivot_offset_x, p.sdf_pivot_offset_x.value_or(p.sdf_pivot_offset.value_or(m.sdf_pivot_offset).x), -1000000, 1000000, true)
FIELD("sdf_pivot_offset.y", sdf_pivot_offset.y, p.sdf_pivot_offset || p.sdf_pivot_offset_y, p.sdf_pivot_offset_y.value_or(p.sdf_pivot_offset.value_or(m.sdf_pivot_offset).y), -1000000, 1000000, true)
FIELD("sdf_scale_mode", sdf_scale_mode, p.sdf_scale_mode, *p.sdf_scale_mode, 0, 1, true)
FIELD("pattern_mapping", pattern_mapping, p.pattern_mapping, *p.pattern_mapping, 0, 1, false)
FIELD("pattern_offset.x", pattern_offset.x, p.pattern_offset_x, *p.pattern_offset_x, -1000000, 1000000, false)
FIELD("pattern_offset.y", pattern_offset.y, p.pattern_offset_y, *p.pattern_offset_y, -1000000, 1000000, false)
FIELD("pattern_scale", pattern_scale, p.pattern_scale, *p.pattern_scale, 0.001, 1000, false)
FIELD("pattern_rotation", pattern_rotation, p.pattern_rotation, *p.pattern_rotation, -1000000, 1000000, false)
FIELD("data_channel", data_channel, p.data_channel, *p.data_channel, 0, 4, false)
FIELD("data_low", data_low, p.data_low, *p.data_low, -1000000, 1000000, false)
FIELD("data_high", data_high, p.data_high, *p.data_high, -1000000, 1000000, false)
// Curvature Fill settings share the Curvature Field's table (curvature_properties.inc).
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  FIELD("curvature." S, curvature.M, p.curvature_##M, *p.curvature_##M, LOW, HIGH, false)
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) \
  FIELD("curvature." S, curvature.M, p.curvature_##M, *p.curvature_##M, 0, 2, false)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
FIELD("curvature.mapping", curvature_mapping, p.curvature_mapping, *p.curvature_mapping, 0, 1, false)
// Thickness Fill settings share the Thickness Field's table (thickness_properties.inc).
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
  FIELD("thickness." S, thickness.M, p.thickness_##M, *p.thickness_##M, LOW, HIGH, false)
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
