// Member, label, minimum, maximum, default, integral. Distances are source pixels.
VECTO_TRACE_NUMBER(colors, "Colors", 2, 256, 64, true)
VECTO_TRACE_NUMBER(tolerance, "Curve Error (px)", 0.05, 1.0, 0.5, false)
VECTO_TRACE_NUMBER(corner_angle, "Corner Angle", 15.0, 120.0, 55.0, false)
VECTO_TRACE_NUMBER(threshold, "Threshold", 0.0, 1.0, 0.5, false)
VECTO_TRACE_NUMBER(min_island_area, "Minimum Island Area (px²)", 0, 16777216, 0, true)
