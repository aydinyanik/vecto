// Height is sampled in owner-local coordinates; Radius controls Gaussian smoothing.
NORMAL_MAP_FIELD(NormalMapSource, source, NormalMapSource::luma, 0, 0)
NORMAL_MAP_FIELD(NormalMapConvention, convention, NormalMapConvention::opengl, 0, 0)
NORMAL_MAP_FIELD(double, strength, 4.0, 0, 100)
NORMAL_MAP_FIELD(double, radius, 1.0, .1, 100)
NORMAL_MAP_FIELD(bool, normalize, true, 0, 1)
