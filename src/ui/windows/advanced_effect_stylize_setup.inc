pixelate_ = new QWidget(this);
auto* pixelate_layout = new QGridLayout(pixelate_);
pixelate_layout->setContentsMargins(0, 0, 0, 0);
pixelate_size_ = field("Pixel Size", "EffectPixelateSizeField",
                        1.0, 1000.0, 12.0, 1.0);
pixelate_size_->setToolTip(QStringLiteral(
    "Square cell size in owner-local document units"));
pixelate_layout->addWidget(keyed(pixelate_size_,"pixelate_size"), 0, 0);
root->addWidget(pixelate_);

setup_chromatic_controls(root);

mosaic_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::mosaic;},
    [this](QWidget* parent){return new MosaicEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
halftone_.install(*root,*this,[](core::EffectType t){return t==core::EffectType::halftone;},
    [this](QWidget* parent){return new HalftoneEffectControls(editor_,selected_,changed_,previewed_,failed_,parent);});
