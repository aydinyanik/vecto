    static constexpr std::array<const char*, 4> inflate_labels{
        "Strength", "Inflation", "Target Area", "Skin Tension"};
    static constexpr std::array<const char*, 4> inflate_help{
        "Blend from the original outline at 0% to the complete balloon skin at 100%, including rounding. Fields can target Strength independently of Inflation.",
        "Positive values puff out the skin; negative values soften and thin the strokes, opening counters. Fields apply the pressure locally. The shape can gain or lose volume.",
        "Soft pressure target relative to source area, not an exact volume constraint. A value of 1 resists collapse while allowing rounding and deflation; larger values add pressure.",
        "Elastic coupling and roundness of the skin. Higher values spread deformation into broader, smoother balloon-like curves."};
    core::BendIntent inflate_defaults; inflate_defaults.kind = core::DeformerKind::inflate;
    for (std::size_t i = 0; i < core::kInflateProperties.size(); ++i) {
      core::visit_inflate_parameter(inflate_defaults, core::kInflateProperties[i],
          [&](double initial, double, double) {
            advanced(QString::fromLatin1(inflate_labels[i]), core::kInflateProperties[i], initial);
            return true;
          });
      auto* numeric = advanced_fields_.back().second;
      auto* field = numeric->editor();
      field->setKeyboardTracking(false);
      const auto help = QString::fromLatin1(inflate_help[i]);
      numeric->setToolTip(help); field->setAccessibleDescription(help);
    }
