VECTO_PARAMETER_BOOL("fluid.enabled", enabled, true)
VECTO_PARAMETER_BOOL("fluid.record_data", record_data, true)
VECTO_PARAMETER_CHOICE("fluid.display", display, fluid_display_name, parse_fluid_display, true)
#define VECTO_FLUID_NUMBER(M,L,LOW,HIGH,D) VECTO_PARAMETER_NUMBER("fluid." #M, M, LOW, HIGH, true)
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
