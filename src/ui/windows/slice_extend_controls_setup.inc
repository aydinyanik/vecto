    slice_cutters_=reference_picker(core::kSliceExtendCutters,QStringLiteral("Cutters"),object_at);
    slice_cutters_->setLabels(QStringLiteral("Cutters"),QStringLiteral("Unassigned"),
        QStringLiteral("Pick a Curve, primitive, Group, or procedural vector result. Cutters include their modifiers and sample evaluated geometry before Push Apart."),
        QStringLiteral("Clear cutters"));
    slice_cutters_label_=new QLabel(QStringLiteral("Cutters"),this); slice_cutters_label_->setBuddy(slice_cutters_);
    bind_default(slice_cutters_,core::kSliceExtendCutters);
    auto* join=join_section_->content();
    const auto slice_number=[&](QString label,std::string_view property,double initial,QString help,QWidget* parent=nullptr) {
      advanced(std::move(label),property,initial,parent);
      auto* numeric=advanced_fields_.back().second; auto* field=numeric->editor();
      field->setKeyboardTracking(false); numeric->setToolTip(help); field->setAccessibleDescription(help);
    };
    slice_number(QStringLiteral("Distance"),core::kSliceExtendDistance,50,
        QStringLiteral("Positive extends, negative retracts, in modifier-local units. Fields can mask this distance or replace it with signed values. Symmetry splits the total distance equally between both sides."));
    slice_number(QStringLiteral("Blend Width"),core::kSliceExtendBlendWidth,0,
        QStringLiteral("Spread the displacement across a band around each cutter. Zero inserts a sharp slice; Smooth Blend eases the transition at both edges."),join);
    slice_number(QStringLiteral("Gap"),core::kSliceExtendGap,0,
        QStringLiteral("Clearance between affected objects. Existing source overlaps are preserved. Objects and nested Groups move as whole units."));
    slice_number(QStringLiteral("Soft Limit"),core::kSliceExtendSoftLimit,0,
        QStringLiteral("Distance over which extension eases into a collision limit. Zero stops directly at contact. Limits reduce extension; they do not scale the source objects."));
    const auto slice_check=[&](QString label,std::string_view property,QString help,QWidget* parent=nullptr) {
      auto* check=new MixedStateCheckBox(std::move(label),parent ? parent : this); check->setToolTip(help);
      check->setAccessibleDescription(help); connect_check(check,property); return check;
    };
    slice_symmetric_=slice_check(QStringLiteral("Symmetry"),core::kSliceExtendSymmetric,
        QStringLiteral("Move both sides by half of Distance, keeping the cutter centered."));
    slice_reverse_=slice_check(QStringLiteral("Flip Side"),core::kSliceExtendReverse,
        QStringLiteral("Swap the affected side. Closed cutters default to outward normals; open cutters use the right-hand normal along the curve."));
    slice_ends_=slice_check(QStringLiteral("Extend Ends"),core::kSliceExtendEnds,
        QStringLiteral("Continue open cutter endpoint tangents through the affected shapes."),join);
    slice_smooth_=slice_check(QStringLiteral("Smooth Blend"),core::kSliceExtendSmooth,
        QStringLiteral("Use an eased S-shaped transition across Blend Width. Off uses a linear transition."),join);
    slice_overlap_=new QComboBox(this); slice_overlap_->setAccessibleName(QStringLiteral("Overlap"));
    slice_overlap_->addItem(QStringLiteral("Push Apart"),QStringLiteral("push"));
    slice_overlap_->addItem(QStringLiteral("Limit Extension"),QStringLiteral("limit"));
    slice_overlap_->addItem(QStringLiteral("Allow Overlap"),QStringLiteral("allow"));
    slice_overlap_->setToolTip(QStringLiteral("Push Apart propagates movement through neighboring objects after all cutters are evaluated. Transform-locked objects stay fixed. If pushing cannot resolve contact, extension is limited."));
    slice_overlap_label_=new QLabel(QStringLiteral("Overlap"),this); slice_overlap_label_->setBuddy(slice_overlap_);
    connect_noise_choice(slice_overlap_,core::kSliceExtendOverlap);
