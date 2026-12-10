PALETTE_FIELD(int, count, 4, 2, 256)
#define PALETTE_COLOR(INDEX, DEFAULT) PALETTE_FIELD(Color, color##INDEX, DEFAULT, 0, 1)
#include "palette_color_fields.inc"
#undef PALETTE_COLOR
