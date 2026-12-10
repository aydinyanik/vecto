#include "material_mapping_fields.inc"
FIELD("mapping_space", mapping_space, p.mapping_space, *p.mapping_space, 0, 1, false)
FIELD("ramp_offset", ramp_offset, p.ramp_offset, *p.ramp_offset, -1000000, 1000000, false)
FIELD("ramp_scale", ramp_scale, p.ramp_scale, *p.ramp_scale, 0.001, 1000, false)
FIELD("ramp_pivot", ramp_pivot, p.ramp_pivot, *p.ramp_pivot, -1000000, 1000000, false)
FIELD("index_spacing", index_spacing, p.index_spacing, *p.index_spacing, 0, 1, false)
FIELD("mode", mode, p.path_mode, *p.path_mode, 0, 1, false)
FIELD("reverse", reverse, p.path_reverse, *p.path_reverse, 0, 1, false)
FIELD("enabled", enabled, p.path_enabled, *p.path_enabled, 0, 1, false)
