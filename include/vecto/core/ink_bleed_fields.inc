// Authored controls. Distances are owner-local document units; Spread is per second.
INK_BLEED_FIELD(double, spread, 60, 0, 1000)
INK_BLEED_FIELD(double, reach, 80, 0, 1000)
INK_BLEED_FIELD(double, density, .75, 0, 1)
INK_BLEED_FIELD(double, dilution, .8, 0, 1)
INK_BLEED_FIELD(double, decay, 3, 0, 20)
INK_BLEED_FIELD(double, feathering, .5, 0, 1)
// Hue rotation in degrees reached at Reach, applied in proportion to travel.
INK_BLEED_FIELD(double, hue_shift, 0, -3600, 3600)
INK_BLEED_FIELD(double, edge_darkening, .5, 0, 1)
INK_BLEED_FIELD(double, edge_width, 4, .5, 100)
INK_BLEED_FIELD(double, diffusion, .35, 0, 1)
INK_BLEED_FIELD(double, paper_scale, 6, .5, 256)
INK_BLEED_FIELD(double, paper_grain, .6, 0, 1)
// Gravity biases the bleed toward a direction; 0 degrees points right, 90 down.
// Flow bends travel along the curl of a large noise; Blend mixes meeting fronts.
INK_BLEED_FIELD(double, flow, .5, 0, 1)
INK_BLEED_FIELD(double, flow_scale, 24, 1, 512)
INK_BLEED_FIELD(double, blend, 6, 0, 100)
INK_BLEED_FIELD(double, gravity, 0, 0, 1)
INK_BLEED_FIELD(double, gravity_direction, 90, -3600, 3600)
INK_BLEED_FIELD(std::int32_t, seed, 0, 0, 1000000)
