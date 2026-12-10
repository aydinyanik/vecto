// Included in FillSettingsControls. Describe controls once; shared binding code
// owns keys, labels, numeric context menus and row visibility.
void configureMaterialAnimation(core::EditorServices& editor,NoiseAnimationAddresses addresses,
    std::function<void()> changed,std::function<void(QString)> failed);
