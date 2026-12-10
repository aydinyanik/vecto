// NOISE_FIELD(member, low, high); integers/enums/switches are discrete.
#define NOISE_SIGNAL_FIELD(TYPE,MEMBER,DEFAULT,LOW,HIGH) NOISE_FIELD(MEMBER,LOW,HIGH)
#include "noise_signal_fields.inc"
#undef NOISE_SIGNAL_FIELD
NOISE_FIELD(mapping,0,2)
// Periodic at the containing Pattern's tile edges (Noise fills inside a Pattern).
NOISE_FIELD(seamless,0,1)
