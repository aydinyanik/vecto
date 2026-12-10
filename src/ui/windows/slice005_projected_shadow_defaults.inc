const bool projected = found->type == core::EffectType::projected_shadow;
blur_radius_->setFieldLabel(projected ? QStringLiteral("Base softness") : found->type==core::EffectType::light_rays ? QStringLiteral("Softness") : found->type==core::EffectType::streaks ? QStringLiteral("Length") : QStringLiteral("Radius"));
blur_radius_->setAccessibleName(blur_radius_->fieldLabel());
blur_radius_->setDefaultValue(projected ? 0.0 : found->type==core::EffectType::light_rays ? 2.0 : found->type==core::EffectType::bloom ? 32.0 : found->type==core::EffectType::streaks ? 100.0 : 12.0);
shadow_x_->setDefaultValue(projected ? 0.0 : 8.0);
shadow_y_->setDefaultValue(projected ? 0.0 : 8.0);
shadow_x_->setAccessibleName(QStringLiteral("Shadow horizontal offset"));
shadow_y_->setAccessibleName(QStringLiteral("Shadow vertical offset"));
