  if (field->kind == core::FieldKind::point) {
    add_group(form, QStringLiteral("Point Source"));
    add_reference(form, QStringLiteral("Source"), core::kFieldPointReference);
    add_number(form, QStringLiteral("Radius"), "field.point.radius");
    add_check(form, QStringLiteral("Use Source Radius"), "field.point.use_source_radius");
    add_check(form, QStringLiteral("Exclude Self"), "field.point.exclude_self");
    add_check(form, QStringLiteral("Include Handles"), "field.point.include_handles");
    return;
  }
  if (field->kind == core::FieldKind::particle_property) {
    add_group(form, QStringLiteral("Attribute"));
    add_combo(form, QStringLiteral("Attribute"), "field.particle.attribute",
        {{"age", "Age (Seconds)"}, {"normalized_age", "Age (Normalized)"}, {"lifetime", "Lifetime"},
         {"remaining_life", "Remaining Life"}, {"position", "Position"}, {"velocity", "Velocity / Speed"},
         {"acceleration", "Acceleration"}, {"size", "Size"}, {"rotation", "Rotation"},
         {"angular_velocity", "Angular Velocity"}, {"color", "Color"}, {"opacity", "Opacity"},
         {"mass", "Mass"}, {"inertia", "Inertia"}, {"stable_random", "Stable Random"}});
    add_combo(form, QStringLiteral("Component"), "field.particle.component",
        {{"magnitude", "Magnitude / Luminance"}, {"x", "X"}, {"y", "Y"}, {"z", "Z"},
         {"red", "Red"}, {"green", "Green"}, {"blue", "Blue"}, {"alpha", "Alpha"},
         {"hue", "Hue"}, {"saturation", "Saturation"}, {"lightness", "Lightness"}, {"luminance", "Luminance"}});
    add_combo(form, QStringLiteral("Read State"), "field.particle.state",
        {{"initial", "Initial / Pre-Mapping"}, {"previous_tick", "Previous Tick"}})->setToolTip(
        QStringLiteral("Size, Color and Opacity read birth attributes by default. Previous Tick reads the last mapped state. "
                       "Motion reads the completed fixed tick; newborn acceleration is zero. All mappings read one immutable snapshot."));
    add_group(form, QStringLiteral("Input Range"));
    add_numbers(form, {QStringLiteral("Input Min"), "field.particle.input_low"},
                {QStringLiteral("Input Max"), "field.particle.input_high"});
    return;
  }
