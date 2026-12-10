    core::BendIntent angle_defaults; angle_defaults.kind = core::DeformerKind::angle_snap;
    for (const auto property : core::kAngleSnapProperties) {
      const bool step = property == core::kAngleSnapStep;
      core::visit_angle_snap_parameter(angle_defaults, property, [&](double initial, double, double) {
        advanced(step ? QStringLiteral("Angle Step") : QStringLiteral("Strength"), property, initial);
        return true;
      });
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = step
          ? QStringLiteral("Allowed line directions in modifier-local degrees. 90° gives horizontal/vertical edges; 45° adds diagonals. Rotate the modifier to rotate these directions.")
          : QStringLiteral("Blend from the original curve (0%) to straight angle-snapped segments (100%). Fields smoothly mask this displacement along the original curve.");
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
