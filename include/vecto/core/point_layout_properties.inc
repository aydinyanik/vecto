// Shared authored layout properties: intent, codec, editing and animation use
// this same list. Angles are degrees; distances are generator-local units.
VECTO_LAYOUT_ENUM(kClonerRadialPattern, "cloner.radial.pattern", cloner_radial_pattern, "Pattern", ClonerRadialPattern, rings, 1)
VECTO_LAYOUT_BOOL(kClonerRadialAvoidDuplicate, "cloner.radial.avoid_duplicate_endpoint", cloner_radial_avoid_duplicate, "Avoid Duplicate Endpoint", true)
VECTO_LAYOUT_NUMBER(kClonerSpiralAngle, "cloner.radial.spiral.angle", cloner_spiral_angle, "Angle Increment", 137.50776405003785)
VECTO_LAYOUT_NUMBER(kClonerSpiralInnerRadius, "cloner.radial.spiral.inner_radius", cloner_spiral_inner_radius, "Inner Radius", 0.0)
VECTO_LAYOUT_BOOL(kClonerSpiralEqualArea, "cloner.radial.spiral.equal_area", cloner_spiral_equal_area, "Equal Area Spacing", true)
VECTO_LAYOUT_COUNT(kClonerRowsCount, "cloner.rows.count", cloner_rows_count, "Rows", 1)
VECTO_LAYOUT_NUMBER(kClonerRowsSpacing, "cloner.rows.spacing", cloner_rows_spacing, "Row Spacing", 50.0)
VECTO_LAYOUT_NUMBER(kClonerRowsOddAlong, "cloner.rows.odd_along", cloner_rows_odd_along, "Odd Row Along Offset", 0.0)
VECTO_LAYOUT_NUMBER(kClonerRowsEvenAlong, "cloner.rows.even_along", cloner_rows_even_along, "Even Row Along Offset", 0.0)
VECTO_LAYOUT_NUMBER(kClonerRowsOddAcross, "cloner.rows.odd_across", cloner_rows_odd_across, "Odd Copy Across Offset", 0.0)
VECTO_LAYOUT_NUMBER(kClonerRowsEvenAcross, "cloner.rows.even_across", cloner_rows_even_across, "Even Copy Across Offset", 0.0)
VECTO_LAYOUT_BOOL(kClonerRowsWrap, "cloner.rows.wrap", cloner_rows_wrap, "Wrap Offsets", false)
