// STROKE_FIELD(member, minimum, maximum)
STROKE_FIELD(stroke_width, 0.0, largest)
STROKE_FIELD(miter_limit, 1.0, largest)
STROKE_FIELD(dash_offset, -largest, largest)
STROKE_FIELD(stroke_pressure_influence, 0.0, 1.0)
STROKE_FIELD(stroke_alignment, 0.0, 0.0)
STROKE_FIELD(stroke_cap, 0.0, 0.0)
STROKE_FIELD(stroke_fit_endpoints, 0.0, 1.0)
STROKE_FIELD(stroke_join, 0.0, 0.0)
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) STROKE_FIELD(MEMBER, LOW, HIGH)
#include "brush_fields.inc"
#undef BRUSH_FIELD
