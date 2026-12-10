// BRUSH_MAPPING_FIELD(address, member, minimum, maximum): a brush mapping's own
// settings; its noise signals and curve points are addressed separately.
BRUSH_MAPPING_FIELD("control", control, 0., 0.)
BRUSH_MAPPING_FIELD("variation_minus", variation_minus, 0., 360000.)
BRUSH_MAPPING_FIELD("variation_plus", variation_plus, 0., 360000.)
BRUSH_MAPPING_FIELD("minimum", minimum, -360000., 360000.)
BRUSH_MAPPING_FIELD("maximum", maximum, -360000., 360000.)
BRUSH_MAPPING_FIELD("input_range", input_range, .001, 1000000.)
BRUSH_MAPPING_FIELD("cycles", cycles, .01, 1000.)
BRUSH_MAPPING_FIELD("phase", phase, -1000000., 1000000.)
BRUSH_MAPPING_FIELD("variation_method", variation_method, 0., 0.)
