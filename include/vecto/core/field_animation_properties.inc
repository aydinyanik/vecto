// Keep dormant channels addressable when Field Type itself is animated.
#define COLOR_RANGE_NUMBER(MEMBER, DEFAULT, LOW, HIGH, LABEL, SCALE) VECTO_PARAMETER_NUMBER("field.color_range." #MEMBER, color_range.MEMBER, LOW, HIGH, true)
#define COLOR_RANGE_BOOL(MEMBER, DEFAULT, LABEL) VECTO_PARAMETER_BOOL("field.color_range." #MEMBER, color_range.MEMBER, true)
#include "color_range_field_properties.inc"
#undef COLOR_RANGE_NUMBER
#undef COLOR_RANGE_BOOL
VECTO_PARAMETER_NUMBER(kFieldSizeX, size.x, 1e-6, 1e6, true)
VECTO_PARAMETER_NUMBER(kFieldSizeY, size.y, 1e-6, 1e6, true)
VECTO_PARAMETER_NUMBER(kFieldDepth, depth, 1e-6, 1e6, true)
VECTO_PARAMETER_NUMBER(kFieldPathRadius, path_radius, positive, 1e6, true)
VECTO_PARAMETER_NUMBER(kFieldPathStart, path_start, 0, 1, true)
VECTO_PARAMETER_NUMBER(kFieldPathEnd, path_end, 0, 1, true)
VECTO_PARAMETER_NUMBER(kFieldPathOffset, path_offset, -1, 1, true)
VECTO_PARAMETER_BOOL(kFieldPathClosed, path_closed, true)
VECTO_PARAMETER_NUMBER(kFieldPaintBlur, paint_blur, 0, kMaxPaintFieldBlur, true)
VECTO_PARAMETER_INTEGER(kFieldRandomSeed, random_seed, INT32_MIN, INT32_MAX, true)
VECTO_PARAMETER_INTEGER(kFieldIndexModulo, index_modulo, 0, kMaxFieldIndexModulo, true)
VECTO_PARAMETER_CHOICE(kFieldIndexPopulation, index_population, index_field_population_name, parse_index_field_population, true)
#define VECTO_OPTICAL_FLOW_NUMBER(P, M, LABEL, LOW, HIGH, STEP) VECTO_PARAMETER_NUMBER(P, optical_flow.M, LOW, HIGH, true)
#define VECTO_OPTICAL_FLOW_CHOICE(P, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE(P, optical_flow.M, optical_flow_name, parse_optical_flow<TYPE>, true)
#include "vecto/core/optical_flow_field_properties.inc"
#undef VECTO_OPTICAL_FLOW_NUMBER
#undef VECTO_OPTICAL_FLOW_CHOICE
VECTO_PARAMETER_CHOICE(kFieldImageChannel, image_channel, image_field_channel_name, parse_image_field_channel, true)
#define VECTO_TIME_NUMBER(P, M, LABEL, LOW, HIGH, STEP) VECTO_PARAMETER_NUMBER(P, time.M, LOW, HIGH, true)
#define VECTO_TIME_INTEGER(P, M, LABEL, LOW, HIGH) VECTO_PARAMETER_INTEGER(P, time.M, LOW, HIGH, true)
#define VECTO_TIME_BOOL(P, M, LABEL) VECTO_PARAMETER_BOOL(P, time.M, true)
#define VECTO_TIME_CHOICE(P, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE(P, time.M, time_field_name, parse_time_field<TYPE>, true)
#include "vecto/core/time_field_properties.inc"
#undef VECTO_TIME_NUMBER
#undef VECTO_TIME_INTEGER
#undef VECTO_TIME_BOOL
#undef VECTO_TIME_CHOICE
#define VECTO_POPULATION_NUMBER(P, M, LABEL, LOW, HIGH, STEP) VECTO_PARAMETER_NUMBER(P, population.M, LOW, HIGH, true)
#define VECTO_POPULATION_BOOL(P, M, LABEL) VECTO_PARAMETER_BOOL(P, population.M, true)
#define VECTO_POPULATION_CHOICE(P, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE(P, population.M, population_field_name, parse_population_field<TYPE>, true)
#include "vecto/core/population_field_properties.inc"
#undef VECTO_POPULATION_NUMBER
#undef VECTO_POPULATION_BOOL
#undef VECTO_POPULATION_CHOICE
#define VECTO_PATH_DATA_NUMBER(P, M, LABEL, LOW, HIGH, STEP) VECTO_PARAMETER_NUMBER(P, path_data.M, LOW, HIGH, true)
#define VECTO_PATH_DATA_CHOICE(P, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE(P, path_data.M, object_field_name, parse_object_field<TYPE>, true)
#include "vecto/core/path_field_properties.inc"
#undef VECTO_PATH_DATA_NUMBER
#undef VECTO_PATH_DATA_CHOICE
#define VECTO_OBJECT_FIELD_NUMBER(P, M, LABEL, LOW, HIGH, STEP) VECTO_PARAMETER_NUMBER(P, object.M, LOW, HIGH, true)
#define VECTO_OBJECT_FIELD_CHOICE(P, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE(P, object.M, object_field_name, parse_object_field<TYPE>, true)
#include "vecto/core/object_field_properties.inc"
#undef VECTO_OBJECT_FIELD_NUMBER
#undef VECTO_OBJECT_FIELD_CHOICE
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) VECTO_PARAMETER_NUMBER("field.curvature." S, curvature.M, LOW, HIGH, true)
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE("field.curvature." S, curvature.M, curvature_name, parse_curvature<TYPE>, true)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
#define VECTO_GROWTH_PARAMETER_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) VECTO_PARAMETER_NUMBER("field.growth." S, growth.M, LOW, HIGH, true)
#define VECTO_GROWTH_PARAMETER_CHOICE(S, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE("field.growth." S, growth.M, growth_name, parse_growth<TYPE>, true)
#define VECTO_GROWTH_PARAMETER_BOOL(S, M, LABEL) VECTO_PARAMETER_BOOL("field.growth." S, growth.M, true)
VECTO_GROWTH_FIELD_PROPERTIES(VECTO_GROWTH_PARAMETER_NUMBER, VECTO_GROWTH_PARAMETER_CHOICE, VECTO_GROWTH_PARAMETER_BOOL)
#undef VECTO_GROWTH_PARAMETER_NUMBER
#undef VECTO_GROWTH_PARAMETER_CHOICE
#undef VECTO_GROWTH_PARAMETER_BOOL
#define VECTO_DATA_SOURCE_PARAMETER_NUMBER(S, M, LABEL, LOW, HIGH) VECTO_PARAMETER_NUMBER("field.data_source." S, data_source.M, LOW, HIGH, true)
#define VECTO_DATA_SOURCE_PARAMETER_INTEGER(S, M, LABEL, LOW, HIGH) VECTO_PARAMETER_INTEGER("field.data_source." S, data_source.M, LOW, HIGH, true)
#define VECTO_DATA_SOURCE_PARAMETER_CHOICE(S, M, LABEL, TYPE) VECTO_PARAMETER_CHOICE("field.data_source." S, data_source.M, data_source_field_name, parse_data_source_field<TYPE>, true)
#define VECTO_DATA_SOURCE_PARAMETER_BOOL(S, M, LABEL) VECTO_PARAMETER_BOOL("field.data_source." S, data_source.M, true)
VECTO_DATA_SOURCE_FIELD_PROPERTIES(VECTO_DATA_SOURCE_PARAMETER_NUMBER, VECTO_DATA_SOURCE_PARAMETER_INTEGER,
                                   VECTO_DATA_SOURCE_PARAMETER_CHOICE, VECTO_DATA_SOURCE_PARAMETER_BOOL)
#undef VECTO_DATA_SOURCE_PARAMETER_NUMBER
#undef VECTO_DATA_SOURCE_PARAMETER_INTEGER
#undef VECTO_DATA_SOURCE_PARAMETER_CHOICE
#undef VECTO_DATA_SOURCE_PARAMETER_BOOL
