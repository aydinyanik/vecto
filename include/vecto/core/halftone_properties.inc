// Member, label, minimum, maximum, default, integral.
VECTO_HALFTONE_NUMBER(width, "Width", 1, 100000, 320, false)
VECTO_HALFTONE_NUMBER(height, "Height", 1, 100000, 240, false)
VECTO_HALFTONE_NUMBER(spacing, "Spacing", 0.1, 100000, 5, false)
VECTO_HALFTONE_NUMBER(row_offset, "Row Offset", 0, 100, 50, false)
VECTO_HALFTONE_NUMBER(size, "Mark Size", 0, 4, 1, false)
VECTO_HALFTONE_NUMBER(rotation, "Mark Rotation", -360000, 360000, 0, false)
// Glyph marks only (Characters, Shape Set).
VECTO_HALFTONE_NUMBER(cycle, "Cycle", 0, 1, 0, false)
VECTO_HALFTONE_NUMBER(cycle_rate, "Cycle Rate", 0, 120, 12, false)
VECTO_HALFTONE_NUMBER(seed, "Seed", 0, 2147483647, 0, true)
