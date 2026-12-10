MASK_FIELD(MaskOperation, operation, MaskOperation::intersect, 0, 3)
MASK_FIELD(MaskInterpretation, interpretation, MaskInterpretation::alpha, 0, 5)
MASK_FIELD(MaskStage, stage, MaskStage::pre_fx, 0, 1)
MASK_FIELD(MaskPlacement, placement, MaskPlacement::output, 0, 3)
MASK_FIELD(MaskTarget, target, MaskTarget::object, 0, 31)
MASK_FIELD(bool, invert, false, 0, 1)
MASK_FIELD(double, strength, 1.0, 0, 1)
MASK_FIELD(double, feather, 0.0, 0, 10000)
// Premultiplied content (PASS-001): the coverage replaces alpha and keeps the stored
// color, for premultiplied renders such as rebuilt render passes.
MASK_FIELD(bool, premultiplied, false, 0, 1)
