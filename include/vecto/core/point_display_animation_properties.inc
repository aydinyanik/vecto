#define VECTO_POINT_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) \
  VECTO_PARAMETER_NUMBER("point_generator." ID, MEMBER, LOW, HIGH, true)
#include "vecto/core/point_generator_properties.inc"
#undef VECTO_POINT_NUMBER
VECTO_PARAMETER_BOOL("point_generator.show_orientation", show_orientation, true)
