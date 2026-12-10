// Included inside AdvancedEffectControls: wrap the existing production controls,
// not a parallel editor. Level channel choice is navigation, so its keys rebind.
QWidget* keyed(QWidget* control, std::string field, QString label = {}, bool animatable = true);

void refresh_animation_keys();
