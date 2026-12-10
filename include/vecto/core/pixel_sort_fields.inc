PIXEL_SORT_FIELD(PixelSortPattern, pattern, PixelSortPattern::linear, 0, 2)
PIXEL_SORT_FIELD(PixelSortMetric, metric, PixelSortMetric::luminosity, 0, 8)
PIXEL_SORT_FIELD(PixelSortMetric, threshold_metric, PixelSortMetric::luminosity, 0, 8)
PIXEL_SORT_FIELD(PixelSortDirection, direction, PixelSortDirection::ascending, 0, 2)
PIXEL_SORT_FIELD(PixelSortOutput, output, PixelSortOutput::result, 0, 3)
PIXEL_SORT_FIELD(bool, invert_threshold, false, 0, 1)
#define PIXEL_SORT_NUMBER(TYPE, MEMBER, DEFAULT, LOW, HIGH, STEP, SCALE, NEUTRAL, SPATIAL, LABEL, TIP) PIXEL_SORT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH)
#include "pixel_sort_numbers.inc"
#undef PIXEL_SORT_NUMBER
