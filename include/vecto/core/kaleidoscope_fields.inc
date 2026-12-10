// Type, member, default, minimum, maximum. Angles are degrees; positions are
// FX-owner local units. Scale is a factor (1 = 100%). Axes produce 2N sectors.
KALEIDOSCOPE_FIELD(std::int32_t, axes, 3, 1, 16)
KALEIDOSCOPE_FIELD(KaleidoscopePattern, pattern, KaleidoscopePattern::radial, 0, 9)
KALEIDOSCOPE_FIELD(KaleidoscopeMirroring, mirroring, KaleidoscopeMirroring::mirror, 0, 1)
KALEIDOSCOPE_FIELD(KaleidoscopeEdge, edge, KaleidoscopeEdge::mirror, 0, 3)
KALEIDOSCOPE_FIELD(double, pattern_size, 96, .001, 1.e6)
KALEIDOSCOPE_FIELD(double, angle, 0, -3600, 3600)
KALEIDOSCOPE_FIELD(double, center_x, 0, -1.e6, 1.e6)
KALEIDOSCOPE_FIELD(double, center_y, 0, -1.e6, 1.e6)
KALEIDOSCOPE_FIELD(double, source_x, 0, -1.e6, 1.e6)
KALEIDOSCOPE_FIELD(double, source_y, 0, -1.e6, 1.e6)
KALEIDOSCOPE_FIELD(double, source_rotation, 0, -3600, 3600)
KALEIDOSCOPE_FIELD(double, source_scale, 1, .001, 100)
