  static const auto definitions = [] {
    std::vector<PropertyDefinition> result{
#define VECTO_AUTOMATA_DEF(M, L, LOW, HIGH, D, I) {"automata." #M, L, PropertyType::number},
      VECTO_AUTOMATA_NUMBERS(VECTO_AUTOMATA_DEF)
#undef VECTO_AUTOMATA_DEF
#define VECTO_AUTOMATA_DEF(M, L, LOW, HIGH, D, I) {"field.automata." #M, L, PropertyType::number},
      VECTO_AUTOMATA_RESPONSE_NUMBERS(VECTO_AUTOMATA_DEF)
#undef VECTO_AUTOMATA_DEF
#define VECTO_PARTICLE_NUMBER(M, L, LOW, HIGH, D, I) {"particle." #M, L, PropertyType::number},
#include "vecto/core/particle_numbers.inc"
#undef VECTO_PARTICLE_NUMBER
#define VECTO_PARTICLE_CHOICE(M, L, T, D, ...) {"particle." #M, L, PropertyType::string},
#include "vecto/core/particle_choices.inc"
#undef VECTO_PARTICLE_CHOICE
      {"particle.emission_enabled", "Emission Enabled", PropertyType::boolean},
      {"particle.particle_collisions", "Particle Collisions", PropertyType::boolean},
      {"particle.use_document_gravity", "Use document gravity", PropertyType::boolean},
      {"particle.prototypes", "Prototype Collection", PropertyType::string},
      {"particle.color", "Initial Color", PropertyType::color},
      {"selection.include", "Include", PropertyType::string},
      {"selection.exclude", "Exclude", PropertyType::string},
      // GAME-032: a Drawing Layer's Show drawing (a drawing id, "" Follow Timing) and a defined
      // character's Active Skin (a Skin id, "" None), both keyable Step choices.
      {"drawing.show", "Show drawing", PropertyType::string},
      {"game.active_skin", "Active Skin", PropertyType::string},
      {"filter_layer.application", "Application", PropertyType::string},
      {"filter_layer.reach", "Reach", PropertyType::number},
      {"dimension.mode", "Measurement", PropertyType::string},
      {"dimension.unit", "Units", PropertyType::string},
    {"dimension.font_family", "Font", PropertyType::string},
    {"dimension.font_style", "Style", PropertyType::string},
    {"dimension.font_weight", "Weight", PropertyType::number},
      {"dimension.text_orientation", "Text Orientation", PropertyType::string},
      {"dimension.offset", "Offset", PropertyType::number},
      {"dimension.text_size", "Text Size", PropertyType::number},
      {"dimension.arrow_size", "Arrow Size", PropertyType::number},
      {"dimension.line_width", "Line Width", PropertyType::number},
      {"dimension.precision", "Decimal Places", PropertyType::number},
      {"recording.hotspot_x", "Hotspot X", PropertyType::number},
      {"recording.hotspot_y", "Hotspot Y", PropertyType::number},
      {"recording.click_duration", "Click Duration (s)", PropertyType::number},
      {"recording.cleanup.enabled", "Cleanup Enabled", PropertyType::boolean},
      {"recording.jitter.enabled", "Remove Jitter Enabled", PropertyType::boolean},
      {"recording.jitter.radius", "Jitter Radius (source px)", PropertyType::number},
      {"recording.jitter.strength", "Jitter Strength", PropertyType::number},
      {"recording.smooth.enabled", "Smooth Motion Enabled", PropertyType::boolean},
      {"recording.smooth.window", "Smoothing Window (s)", PropertyType::number},
      {"recording.smooth.strength", "Smoothing Strength", PropertyType::number},
      {"video.start", "Clip Start (s)", PropertyType::number},
      {"video.in", "Source In (s)", PropertyType::number},
      {"video.out", "Source Out (s; 0 = end)", PropertyType::number},
      {"retime.mode", "Retime Mode", PropertyType::string},
      {"retime.speed", "Speed (%)", PropertyType::number},
      {"retime.source_time", "Source Time (s)", PropertyType::number},
      {"retime.interpolation", "Frame Interpolation", PropertyType::string},
      {"retime.quality", "Flow Quality", PropertyType::string},
      {"retime.range", "Motion Range", PropertyType::string},
      {"retime.smoothness", "Smoothness (%)", PropertyType::number},
      {"retime.cut_detect", "Scene Cut Detection", PropertyType::boolean},
      {"retime.remove_duplicates", "Remove Duplicate Frames", PropertyType::boolean},
      {"retime.cut_threshold", "Cut Threshold (%)", PropertyType::number},
      {"retime.shutter_angle", "Shutter Angle", PropertyType::number},
      {"retime.blur_samples", "Blur Samples", PropertyType::number},
      {"clip.gain", "Audio Gain", PropertyType::number},
      {"clip.mute", "Mute", PropertyType::boolean},
      {"composition.in", "Parent In (s)", PropertyType::number},
      {"composition.out", "Parent Out (s)", PropertyType::number},
      {"composition.offset", "Source Offset (s)", PropertyType::number},
      {"composition.speed", "Speed", PropertyType::number},
      {"composition.hold", "Hold Frame (s)", PropertyType::number},
      {"composition.playback", "Playback", PropertyType::string},
      {"composition.ignore_background", "Ignore Source Background", PropertyType::boolean},
      {"composition.preserve_frame_rate", "Preserve Source Frame Rate", PropertyType::boolean},
#define VECTO_GROWTH_NUMBER(M, L, S, LOW, HIGH, D, I, F, K) {"growth." #M, L, PropertyType::number},
#define VECTO_GROWTH_BOOL(M, L, S, D, K) {"growth." #M, L, PropertyType::boolean},
#include "vecto/core/growth_properties.inc"
#undef VECTO_GROWTH_NUMBER
#undef VECTO_GROWTH_BOOL
#define VECTO_POINT_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) {"point_generator." ID,LABEL,PropertyType::number},
#include "vecto/core/point_generator_properties.inc"
#undef VECTO_POINT_NUMBER
      {"point_generator.show_orientation","Show Orientation",PropertyType::boolean},
      {"point_generator.display_color","Display Color",PropertyType::color},
      {"point_cloud.display_size", "Point Size", PropertyType::number},
      {"point_cloud.show_orientation", "Show Orientation", PropertyType::boolean},
      {"point_cloud.display_color", "Display Color", PropertyType::color},
#define VECTO_PACK_NUMBER(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) {"packing." ID, LABEL, PropertyType::number},
#include "vecto/core/packing_properties.inc"
#undef VECTO_PACK_NUMBER
      {"packing.fixed_layout", "Fixed Layout", PropertyType::boolean},
      {"packing.scale_field", "Scale Field", PropertyType::string},
      {"packing.mask_field", "Mask Field", PropertyType::string},
      {"circle_packing.target", "Target Curve", PropertyType::string},
#define VECTO_CIRCLE_CHOICE(M, L, T, D, N) {"circle_packing." #M, L, PropertyType::string},
#include "vecto/core/circle_packing_choices.inc"
#undef VECTO_CIRCLE_CHOICE
#define VECTO_CIRCLE_NUMBER(M, L, LOW, HIGH, D, I) {"circle_packing." #M, L, PropertyType::number},
#include "vecto/core/circle_packing_numbers.inc"
#undef VECTO_CIRCLE_NUMBER
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I) {"halftone." #M, L, PropertyType::number},
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
      {"halftone.source", "Source", PropertyType::string},
      {"halftone.custom_shape", "Custom Shape", PropertyType::string},
      {"halftone.shape", "Shape", PropertyType::string},
      {"halftone.channel", "Channel", PropertyType::string},
      {"halftone.characters", "Character Set", PropertyType::string},
      {"halftone.font_family", "Font Family", PropertyType::string},
      {"halftone.font_style", "Font Style", PropertyType::string},
      {"halftone.order", "Order", PropertyType::string},
      {"halftone.fit", "Fit", PropertyType::string},
      {"halftone.shapes", "Shape Set", PropertyType::string},
      {"halftone.invert", "Invert", PropertyType::boolean},
      {"halftone.preserve_colors", "Preserve Sampled Colors", PropertyType::boolean},
      {"speed_lines.layout", "Layout", PropertyType::string},
      {"speed_lines.style", "Style", PropertyType::string},
      {"speed_lines.frame_width", "Frame Width", PropertyType::number},
      {"speed_lines.frame_height", "Frame Height", PropertyType::number},
      {"speed_lines.grow", "Grow", PropertyType::number},
      {"speed_lines.grow_stagger", "Stagger", PropertyType::number},
      {"speed_lines.grow_from", "Grow From", PropertyType::string},
      {"speed_lines.band_width", "Band Width", PropertyType::number},
      {"speed_lines.center_x", "Center X", PropertyType::number},
      {"speed_lines.center_y", "Center Y", PropertyType::number},
      {"speed_lines.clear_width", "Clear Width", PropertyType::number},
      {"speed_lines.clear_height", "Clear Height", PropertyType::number},
      {"speed_lines.clear_roundness", "Roundness", PropertyType::number},
      {"speed_lines.clear_rotation", "Clear Rotation", PropertyType::number},
      {"speed_lines.edge_jitter", "Edge Jitter", PropertyType::number},
      {"speed_lines.count", "Count", PropertyType::number},
      {"speed_lines.angle", "Angle", PropertyType::number},
      {"speed_lines.angle_jitter", "Angle Jitter", PropertyType::number},
      {"speed_lines.spacing_random", "Spacing Random", PropertyType::number},
      {"speed_lines.bundling", "Bundling", PropertyType::number},
      {"speed_lines.bundle_size", "Bundle Size", PropertyType::number},
      {"speed_lines.length", "Length", PropertyType::number},
      {"speed_lines.length_random", "Length Random", PropertyType::number},
      {"speed_lines.width", "Width", PropertyType::number},
      {"speed_lines.width_random", "Width Random", PropertyType::number},
      {"speed_lines.taper_start", "Taper Start", PropertyType::number},
      {"speed_lines.taper_end", "Taper End", PropertyType::number},
      {"speed_lines.taper_curve", "Taper Curve", PropertyType::number},
      {"speed_lines.bend", "Bend", PropertyType::number},
      {"speed_lines.color", "Color", PropertyType::color},
      {"speed_lines.paper_color", "Paper", PropertyType::color},
      {"speed_lines.end_color", "End Color", PropertyType::color},
      {"speed_lines.gradient", "Gradient", PropertyType::number},
      {"speed_lines.fade_start", "Fade Start", PropertyType::number},
      {"speed_lines.fade_end", "Fade End", PropertyType::number},
      {"speed_lines.roughness", "Roughness", PropertyType::number},
      {"speed_lines.roughness_scale", "Roughness Scale", PropertyType::number},
      {"speed_lines.line_opacity", "Line Opacity", PropertyType::number},
      {"speed_lines.opacity_random", "Opacity Random", PropertyType::number},
      {"speed_lines.fill_start", "Fill Start", PropertyType::number},
      {"speed_lines.streaks", "Streaks", PropertyType::number},
      {"speed_lines.outline_width", "Outline", PropertyType::number},
      {"speed_lines.boil_hold", "Boil Hold", PropertyType::number},
      {"speed_lines.boil_amount", "Boil Amount", PropertyType::number},
      {"speed_lines.travel", "Travel", PropertyType::number},
      {"speed_lines.seed", "Seed", PropertyType::number},
      {"image_trace.mode", "Mode", PropertyType::string},
#define VECTO_TRACE_NUMBER(M, L, LOW, HIGH, D, I) {"image_trace." #M, L, PropertyType::number},
#include "vecto/core/image_trace_properties.inc"
#undef VECTO_TRACE_NUMBER
      {"image_trace.ignore_white", "Ignore White", PropertyType::boolean},
      {kTransformPositionX, "Position X", PropertyType::number},
      {kTransformPositionY, "Position Y", PropertyType::number},
      {kTransformRotation, "Rotation", PropertyType::number},
      {kTransformScaleX, "Scale X", PropertyType::number},
      {kTransformScaleY, "Scale Y", PropertyType::number},
      {kTransformOriginX, "Origin X", PropertyType::number},
      {kTransformOriginY, "Origin Y", PropertyType::number},
      {kNodeVisibility, "Visibility", PropertyType::visibility},
      {kNodeClipChildren, "Clip children", PropertyType::boolean},
      {kNodeGuide, "Guide", PropertyType::boolean},  // GAME-034
      {kNodeDrawOrder, "Draw Order", PropertyType::number, {}, -99.0, 99.0, 1.0},  // GAME-035
      {kNodeIgnoreClip, "Ignore clip", PropertyType::string},
      {kNodeOpacity, "Opacity", PropertyType::number, {}, 0.0, 1.0, 0.01},
      {kNodeBlendMode, "Blend Mode", PropertyType::string},
      {kBaseFillColor, "Fill Color", PropertyType::color},
      {kTextFontFamily, "Font Family", PropertyType::string},
      {kTextFontStyle, "Font Style", PropertyType::string},
      {kTextFontWeight, "Font Weight", PropertyType::number},
      {kTextFontStretch, "Font Stretch", PropertyType::number},
      {kTextSize, "Text Size", PropertyType::number},
      {kTextFrameWidth, "Frame Width", PropertyType::number},
      {kTextFrameHeight, "Frame Height", PropertyType::number},
      {kTextTracking, "Tracking", PropertyType::number},
      {kTextLeading, "Leading", PropertyType::number},
      {kTextAlignment, "Alignment", PropertyType::alignment},
      {kTextPathReference, "Curve", PropertyType::string},
      {kTextPathContour, "Curve Contour", PropertyType::number},
      {kTextPathStart, "Curve Start", PropertyType::number},
      {kTextPathEnd, "Curve End", PropertyType::number},
      {kTextPathNormalOffset, "Normal Offset", PropertyType::number},
      {kTextPathFlipDirection, "Flip Direction", PropertyType::boolean},
      {kTextPathDeform, "Deform Text", PropertyType::boolean},
      {kNodeEnabled, "Enabled", PropertyType::boolean},
      {kBlendSpacingMode, "Spacing", PropertyType::string},
      {kBlendColorSpace, "Color interpolation", PropertyType::string},
      {kBlendLongestHueRoute, "Longest hue route", PropertyType::boolean},
      {kBlendShapeSpline, "Shape Spline", PropertyType::string},
      {kBlendColorSpline, "Color Spline", PropertyType::string},
      {kBlendIntermediateCount, "Specified Steps", PropertyType::number},
      {kBlendDistance, "Specified Distance", PropertyType::number},
      {.id = kBlendRangeStart, .label = "Start", .type = PropertyType::number, .minimum = 0.0,
       .maximum = 1.0, .decimals = 3},
      {.id = kBlendRangeEnd, .label = "End", .type = PropertyType::number, .minimum = 0.0,
       .maximum = 1.0, .decimals = 3},
      {.id = kBlendRangeOffset, .label = "Offset", .type = PropertyType::number, .decimals = 3},
      {kBlendRangeMapFull, "Map to Full Range", PropertyType::boolean},
      {kBlendRangeWrap, "Wrap Around", PropertyType::boolean},
      {kBlendAlign, "Align", PropertyType::string},
      {kBlendReverseSpine, "Reverse Spine", PropertyType::boolean},
      {kBlendReverseStacking, "Reverse Front-to-Back", PropertyType::boolean},
      {kBlendDrawOrder, "Draw Order", PropertyType::string},
      {kTextDrawOrder, "Draw Order", PropertyType::string},
      {kTextContent, "Text", PropertyType::string},
      {kImageFit, "Image Fit", PropertyType::string, "fit|fill|stretch"},
      {kTextFieldDecimals, "Decimals", PropertyType::string, "auto|0|1|2|3|4|5|6"},
      {kTextFieldDecimalSign, "Decimal Sign", PropertyType::string, "point|comma"},
      {.id = kBlendDrawOrderSeed, .label = "Order Seed", .type = PropertyType::number, .minimum = 0.0,
       .maximum = double(kGeneratedDrawOrderSeedMaximum), .decimals = 0},
      {.id = kTextDrawOrderSeed, .label = "Order Seed", .type = PropertyType::number, .minimum = 0.0,
       .maximum = double(kGeneratedDrawOrderSeedMaximum), .decimals = 0},
      {kBlendCombineEffects, "Combine Effects", PropertyType::boolean},
      {kBlendSpine, "Spine", PropertyType::string},
      {kBlendReverseA, "Reverse Source A", PropertyType::boolean},
      {kBlendReverseB, "Reverse Source B", PropertyType::boolean},
      {kBooleanMode, "Boolean Mode", PropertyType::string, "union|difference|intersection|xor|compound|punch"},
      {kBooleanCompoundWindingRule, "Compound Winding Order", PropertyType::string, "non-zero|even-odd"},
      {kBooleanBaseFillEnabled, "Boolean Top Fill", PropertyType::boolean},
      {kBooleanPunchDirection, "Punch Direction (degrees)", PropertyType::number},
      {kBooleanPunchUseMotion, "Punch Use Motion", PropertyType::boolean},
      {kBooleanPunchExit, "Punch Exit", PropertyType::string, "first|through"},
      {kBooleanPunchOutput, "Punch Output", PropertyType::string, "bulge|slug"},
      {kBendStrength, "Strength (degrees)", PropertyType::number},
      {kBendAxis, "Axis", PropertyType::string},
      {kBendMode, "Mode", PropertyType::string},
      {kBendWidth, "Cage Width", PropertyType::number},
      {kBendHeight, "Cage Height", PropertyType::number},
      {kBendStart, "Start Limit", PropertyType::number},
      {kBendEnd, "End Limit", PropertyType::number},
      {kDeformerTargets, "Targets", PropertyType::string},
      {kDeformerSpaceMode, "Deformation", PropertyType::string},
      {kDeformerAmplitude, "Amplitude", PropertyType::number},
      {kDeformerFrequency, "Frequency", PropertyType::number},
      {kDeformerPhase, "Phase (degrees)", PropertyType::number},
      {kDeformerAmount, "Amount (percent)", PropertyType::number},
      {kWaveWaveform, "Waveform", PropertyType::string},
      {kWaveSkew, "Skew (percent)", PropertyType::number},
      {kWaveRoundness, "Roundness (percent)", PropertyType::number},
      {kWaveFullness, "Fullness (percent)", PropertyType::number},
      {kWaveBias, "Bias", PropertyType::string},
      {kWaveWholeCycles, "Whole Cycles", PropertyType::boolean},
      {kStrokeWidthScale, "Stroke Width Scale", PropertyType::number},
      {kGridSnapSpacingX, "Grid Spacing X", PropertyType::number},
      {kGridSnapSpacingY, "Grid Spacing Y", PropertyType::number},
      {kGridSnapOffsetX, "Offset X", PropertyType::number},
      {kGridSnapOffsetY, "Offset Y", PropertyType::number},
      {kGridSnapFuse, "Fuse", PropertyType::boolean},
      {kInflateStrength, "Strength", PropertyType::number},
      {kFitCurveBoundary, "Boundary", PropertyType::string},
      {kFitCurveStrength, "Strength", PropertyType::number},
      {kFitCurvePreservation, "Shape Preservation", PropertyType::number},
      {kFitCurveSmoothing, "Boundary Smoothing", PropertyType::number},
      {kFitCurveOffset, "Boundary Offset", PropertyType::number},
      {kFitCurveAutoCage, "Auto Source Cage", PropertyType::boolean},
      {kAngleSnapStep, "Angle Step", PropertyType::number},
      {kAngleSnapStrength, "Strength", PropertyType::number},
      {kSliceExtendCutters, "Cutters", PropertyType::string},
      {kSliceExtendDistance, "Distance", PropertyType::number},
      {kSliceExtendBlendWidth, "Blend Width", PropertyType::number},
      {kSliceExtendGap, "Minimum Gap", PropertyType::number},
      {kSliceExtendSoftLimit, "Soft Limit", PropertyType::number},
      {kSliceExtendOverlap, "Overlap", PropertyType::string},
      {kSliceExtendSymmetric, "Symmetry", PropertyType::boolean},
      {kSliceExtendReverse, "Flip Side", PropertyType::boolean},
      {kSliceExtendEnds, "Extend Ends", PropertyType::boolean},
      {kSliceExtendSmooth, "Smooth Blend", PropertyType::boolean},
      {kRigBindingInfluence, "Influence", PropertyType::number},
      {kRigBindingStartWidth, "Start Width", PropertyType::number},
      {kRigBindingEndWidth, "End Width", PropertyType::number},
      {kRigBindingDeltaMush, "Delta Mush", PropertyType::boolean},
      {kRigBindingMushAmount, "Mush Amount", PropertyType::number},
      {kRigBindingMushRadius, "Mush Radius", PropertyType::number},
      {kRigMeshTriangles, "Triangles", PropertyType::number},
      {kRigMeshExpansion, "Expansion", PropertyType::number},
      {kRigMeshRefinement, "Refinement", PropertyType::number},
      {kRigMeshEngine, "Engine", PropertyType::string},
      {kRigMeshMode, "Mesh", PropertyType::string},
      {kInflateAmount, "Inflation", PropertyType::number},
      {kInflateArea, "Target Area", PropertyType::number},
      {kInflateTension, "Skin Tension", PropertyType::number},
      {kEnvelopeCornerProperties[0], "Top Left X", PropertyType::number},
      {kEnvelopeCornerProperties[1], "Top Left Y", PropertyType::number},
      {kEnvelopeCornerProperties[2], "Top Right X", PropertyType::number},
      {kEnvelopeCornerProperties[3], "Top Right Y", PropertyType::number},
      {kEnvelopeCornerProperties[4], "Bottom Right X", PropertyType::number},
      {kEnvelopeCornerProperties[5], "Bottom Right Y", PropertyType::number},
      {kEnvelopeCornerProperties[6], "Bottom Left X", PropertyType::number},
      {kEnvelopeCornerProperties[7], "Bottom Left Y", PropertyType::number},
      {kEnvelopeCoordinateMode, "Coordinates", PropertyType::string},
      {kEnvelopeInterpolation, "Interpolation", PropertyType::string},
      {kPerspectiveHorizontal, "Horizontal Convergence", PropertyType::number},
      {kPerspectiveVertical, "Vertical Convergence", PropertyType::number},
      {kWarpColumns, "Grid Columns", PropertyType::number},
      {kWarpRows, "Grid Rows", PropertyType::number},
      {kNoiseStrength, "Noise Strength", PropertyType::number},
      {kNoiseOffset, "Noise Offset", PropertyType::number},
      {kNoiseDirection, "Noise Direction", PropertyType::string},
      {kNoiseAngle, "Noise Angle", PropertyType::number},
      {kNoiseIterations, "Noise Iterations", PropertyType::number},
      {kSplineReference, "Spline Curve", PropertyType::string},
      {kSplineRailReference, "Rail Curve", PropertyType::string},
      {kSplineOffset, "Spline Offset", PropertyType::number},
      {kSplineFitMode, "Size Mode", PropertyType::string},
      {kSplineBoundaryMode, "Start / End", PropertyType::string},
      {kSplineOrient, "Orient to Spline", PropertyType::boolean},
      {kSplineReverse, "Reverse Spline", PropertyType::boolean},
      {kSplineStretchToRail, "Stretch to Rail", PropertyType::boolean},
      {kSplineAlignBaseline, "Align Baseline to Spline", PropertyType::boolean},
      {kSplineScale, "Scale", PropertyType::number},
      {kSplineRotation, "Rotate", PropertyType::number},
      {kSplineNormalOffset, "Normal Offset", PropertyType::number},
      {kCurlStartEnabled, "Start Curl", PropertyType::boolean},
      {kCurlEndEnabled, "End Curl", PropertyType::boolean},
      {kCurlStartFlip, "Flip Start Curl", PropertyType::boolean},
      {kCurlEndFlip, "Flip End Curl", PropertyType::boolean},
      {kCurlOffset, "Range Offset", PropertyType::number},
      {kCurlDistribution, "Multiple Curves", PropertyType::string},
      {kCurlCoil, "Coil", PropertyType::number},
      {kCurlAmount, "Curl Amount", PropertyType::number},
      {kCurlConnectedNetwork, "Connected Network", PropertyType::boolean},
      {kRadialCenterX, "Center X", PropertyType::number},
      {kRadialCenterY, "Center Y", PropertyType::number},
      {kRadialRadius, "Radius", PropertyType::number},
      {kRadialScale, "Scale", PropertyType::number},
      {kInversionStrength, "Strength", PropertyType::number},
      {kInversionCenterLimit, "Center Limit", PropertyType::number},
      {kMobiusProperties[0], "A Real", PropertyType::number},
      {kMobiusProperties[1], "A Imaginary", PropertyType::number},
      {kMobiusProperties[2], "B Real", PropertyType::number},
      {kMobiusProperties[3], "B Imaginary", PropertyType::number},
      {kMobiusProperties[4], "C Real", PropertyType::number},
      {kMobiusProperties[5], "C Imaginary", PropertyType::number},
      {kMobiusProperties[6], "D Real", PropertyType::number},
      {kMobiusProperties[7], "D Imaginary", PropertyType::number},
      {kMobiusStrength, "Strength", PropertyType::number},
      {kMobiusPoleLimit, "Pole Limit", PropertyType::number},
      {kJuliaReal, "C Real", PropertyType::number},
      {kJuliaImaginary, "C Imaginary", PropertyType::number},
      {kJuliaStrength, "Strength", PropertyType::number},
      {kJuliaFalloff, "Falloff", PropertyType::number},
      {kJuliaScale, "Scale", PropertyType::number},
      {kJuliaDetail, "Detail", PropertyType::number},
      {kSpirographTravelLength, "Travel Length", PropertyType::number},
      {kSpirographCycleLength, "Cycle Length", PropertyType::number},
      {kSpirographAmplitude, "Amplitude", PropertyType::number},
      {kSpirographRotatingPen, "Rotating Pen", PropertyType::boolean},
      {kSpirographAlignment, "Alignment", PropertyType::string},
      {kSpirographPathOffset, "Path Offset", PropertyType::number},
      {kRadialRotation, "Rotation", PropertyType::number},
      {kGenerateKind, "Generate Type", PropertyType::string},
      {"fluid.source", "Point Source", PropertyType::string},
      {"fluid.enabled", "Simulation Enabled", PropertyType::boolean},
      {"fluid.record_data", "Data Gradient Data", PropertyType::boolean},
      {"fluid.display", "Display", PropertyType::string},
#define VECTO_FLUID_NUMBER(M,L,LOW,HIGH,D) {"fluid." #M, L, PropertyType::number},
#include "vecto/core/fluid_numbers.inc"
#undef VECTO_FLUID_NUMBER
      {"trail.trace", "Trace", PropertyType::string},
      {"trail.length_mode", "Length Mode", PropertyType::string},
      {"trail.remap_by", "Thickness Remap By", PropertyType::string},
      {"trail.retract_at_rest", "Retract at Rest", PropertyType::boolean},
      {"trail.limit_speed_distance", "Limit Speed Distance", PropertyType::boolean},
#define VECTO_TRAIL_NUMBER(M, L, LOW, HIGH, D) {"trail." #M, L, PropertyType::number},
#include "vecto/core/trail_numbers.inc"
#undef VECTO_TRAIL_NUMBER
      {"maze.algorithm", "Algorithm", PropertyType::string},
      {"maze.layout", "Cell Layout", PropertyType::string},
      {"maze.solution_source", "Maze", PropertyType::string},
      {"maze.cutters", "Cutters", PropertyType::string},
      {"maze.cut_mode", "Cutter Mode", PropertyType::string},
#define VECTO_MAZE_NUMBER(M, L, LOW, HIGH, D, I) {"maze." #M, L, PropertyType::number},
#include "vecto/core/maze_numbers.inc"
#undef VECTO_MAZE_NUMBER
      {"maze.automatic_openings", "Automatic Entrance / Exit", PropertyType::boolean},
      {"maze.show_solution", "Show Winning Line", PropertyType::boolean},
      {"puzzle.outline_shape", "Outline Shape", PropertyType::string},
      {"puzzle.cut_lines", "Cut Lines", PropertyType::string},
      {"puzzle.tab_profile", "Tab Profile", PropertyType::string},
#define VECTO_PUZZLE_CHOICE(M, L, N) {"puzzle." #M, L, PropertyType::string},
      VECTO_PUZZLE_CHOICES(VECTO_PUZZLE_CHOICE)
#undef VECTO_PUZZLE_CHOICE
#define VECTO_PUZZLE_NUMBER(M, L, LOW, HIGH, I) {"puzzle." #M, L, PropertyType::number},
      VECTO_PUZZLE_NUMBERS(VECTO_PUZZLE_NUMBER)
#undef VECTO_PUZZLE_NUMBER
      {"puzzle.inset_border", "Inset Border", PropertyType::boolean},
      {"repeat.iterations", "Iterations", PropertyType::number},
      {"repeat.mode", "Each Iteration Starts From", PropertyType::string},
      {"repeat.output", "Keep", PropertyType::string},
      {"repeat.include_source", "Include Source", PropertyType::boolean},
      {"repeat.draw_order", "Stacking", PropertyType::string},
#define VECTO_TRANSFORM_MODIFIER_DEFINITION(M, L, LOW, HIGH, D) {"transform_modifier." #M, L, PropertyType::number},
      VECTO_TRANSFORM_MODIFIER_NUMBERS(VECTO_TRANSFORM_MODIFIER_DEFINITION)
#undef VECTO_TRANSFORM_MODIFIER_DEFINITION
      {"transform_modifier.uniform_scale", "Link Scale", PropertyType::boolean},
      {"transform_modifier.pivot_mode", "Pivot", PropertyType::string},
      {kGenerateDrawOrder, "Draw Order", PropertyType::string},
      {.id = kGenerateDrawOrderSeed, .label = "Order Seed", .type = PropertyType::number, .minimum = 0.0,
       .maximum = double(kGeneratedDrawOrderSeedMaximum), .decimals = 0},
      {kGenerateDistance, "Distance", PropertyType::number},
      {kOverlapTrimGap, "Gap", PropertyType::number},
      {kGenerateLineJoin, "Line Join", PropertyType::string},
      {kOutlineMode, "Output Mode", PropertyType::string},
      {kOutlineSeparated, "Separated", PropertyType::boolean},
      {kOutlineAlignment, "Alignment", PropertyType::string},
      {kOutlineOffset, "Outline Offset", PropertyType::number},
      {kOutlineWidth, "Outline Width", PropertyType::number},
#define VECTO_HIGHLIGHT_NUMBER(M, L, LOW, HIGH, D) {"highlight." #M, L, PropertyType::number},
#include "vecto/core/edge_highlight_properties.inc"
#undef VECTO_HIGHLIGHT_NUMBER
      {kGenerateStrength, "Blend Strength", PropertyType::number},
      {kMorphProgress, "Progress", PropertyType::number},
      {kKnifeOutlineCutEdges, "Outline Cut Edges", PropertyType::boolean},
      {kExtrudeDirection, "Direction", PropertyType::number},
      {kExtrudeShowSides, "Show Sides", PropertyType::boolean},
      {kExtrudeShowRear, "Show Rear", PropertyType::boolean},
      {kExtrudeProjection, "Projection", PropertyType::string},
      {kExtrudeVanishingX, "Vanishing X", PropertyType::number},
      {kExtrudeVanishingY, "Vanishing Y", PropertyType::number},
      {kExtrudeFocalLength, "Focal Length", PropertyType::number},
      {kGridPattern, "Pattern", PropertyType::string},
      {kGridOutput, "Output", PropertyType::string},
      {kGridFit, "Cell Fit", PropertyType::string},
      {kGridDepth, "Depth", PropertyType::number},
      {kGridMinCellSize, "Minimum Cell Size", PropertyType::number},
      {kGridDetail, "Detail", PropertyType::number},
      {kGridSplitBias, "Split Bias", PropertyType::number},
      {kGridSplitProgress, "Split Progress", PropertyType::number},
      {kGridColumns, "Columns", PropertyType::number},
      {kGridRows, "Rows", PropertyType::number},
      {kGridWidth, "Grid Width", PropertyType::number},
      {kGridHeight, "Grid Height", PropertyType::number},
      {kGridSeed, "Seed", PropertyType::number},
      {kGridRandomOffsetX, "Random Offset X", PropertyType::number},
      {kGridRandomOffsetY, "Random Offset Y", PropertyType::number},
      {kGridRandomScale, "Random Scale", PropertyType::number},
      {kGridRandomScaleBias, "Scale Bias", PropertyType::number},
      {kGridRandomRotation, "Random Rotation", PropertyType::number},
      {kResampleMode, "Resample Mode", PropertyType::string},
      {kResampleTolerance, "Tolerance", PropertyType::number},
      {kResampleSpacing, "Spacing", PropertyType::number},
      {kResampleInterpolation, "Interpolation", PropertyType::string},
      {kResampleTension, "Tension", PropertyType::number},
      {kRoundingRadius, "Radius", PropertyType::number},
      {kRoundingSharedLimit, "Shared Limit", PropertyType::boolean},
      {kVertexBevelStyle, "Style", PropertyType::string},
      {kVertexBevelRadius, "Radius", PropertyType::number},
      {kVertexBevelMinimumAngle, "Minimum Angle", PropertyType::number},
      {kVertexBevelMaximumAngle, "Maximum Angle", PropertyType::number},
      {kVertexBevelPatchBias, "Patch Bias", PropertyType::number},
      {kBezierHandlesAnchorShape, "Anchor Shape", PropertyType::string},
      {kBezierHandlesAnchorSize, "Anchor Size", PropertyType::number},
      {kBezierHandlesHandleShape, "Handle Shape", PropertyType::string},
      {kBezierHandlesHandleSize, "Handle Size", PropertyType::number},
      {kBezierHandlesTangentLength, "Tangent Length", PropertyType::number},
      {kBezierHandlesRotation, "Marker Rotation", PropertyType::number},
      {kBezierHandlesShowSource, "Show Source", PropertyType::boolean},
      {kBezierHandlesAlignToPath, "Align to Path", PropertyType::boolean},
      {kBezierHandlesFlipDirection, "Flip Direction", PropertyType::boolean},
      {"trim.units", "Units", PropertyType::string},
      {kTrimConnectedNetwork, "Connected Network", PropertyType::boolean},
      {kTrimStart, "Start", PropertyType::number},
      {kTrimEnd, "End", PropertyType::number},
      {kTrimOffset, "Path Offset", PropertyType::number},
      {kTrimDistribution, "Distribution", PropertyType::string},
#define VECTO_TRIM_PROPERTY(ID, MEMBER, LABEL, LOW, HIGH, DEFAULT, INTEGER) {"trim." ID, LABEL, PropertyType::number},
#include "vecto/core/trim_properties.inc"
#undef VECTO_TRIM_PROPERTY
      {"trim.reverse", "Reverse Order", PropertyType::boolean},
      {kCrossCutGapSize, "Gap Size", PropertyType::number},
      {kCrossCutTrimByGap, "Trim by Gap", PropertyType::boolean},
      {kCrossCutReverseObjects, "Reverse Object Order", PropertyType::boolean},
      {kCrossCutReversePath, "Reverse Path Direction", PropertyType::boolean},
      {kExtendMode, "Mode", PropertyType::string},
      {kExtendDistance, "Extension Distance", PropertyType::number},
      {kExtendStart, "Extend Start", PropertyType::boolean},
      {kExtendEnd, "Extend End", PropertyType::boolean},
      {kExtendStabilize, "Stabilize", PropertyType::boolean},
      {kExtendFramesBack, "Frames Back", PropertyType::number},
      {kExtendFramesForward, "Frames Forward", PropertyType::number},
      {kSymmetryCenterX, "Center X", PropertyType::number},
      {kSymmetryCenterY, "Center Y", PropertyType::number},
      {kSymmetryAxes, "Axes", PropertyType::number},
      {kSymmetryAngle, "Axis Angle", PropertyType::number},
      {kSymmetryPattern, "Pattern", PropertyType::string},
      {kSymmetryTrimOverlap, "Trim Overlap", PropertyType::boolean},
      {kSubdivideDivisions, "Divisions", PropertyType::number},
      {kSubdivideInterpolation, "Interpolation", PropertyType::string},
      {kSubdivideTension, "Tension", PropertyType::number},
      {kSegmentizeLength, "Segment Length", PropertyType::number},
      {kSegmentizeInterpolation, "Interpolation", PropertyType::string},
      {kSegmentizeTension, "Tension", PropertyType::number},
      {kInterpolateMode, "Mode", PropertyType::string},
      {kInterpolateTension, "Tension", PropertyType::number},
      {kInterpolateStrength, "Strength", PropertyType::number},
      {kWeldDistance, "Weld Distance", PropertyType::number},
      {kBridgeMaximumDistance, "Maximum Distance", PropertyType::number},
      {kBridgeCurvature, "Curvature", PropertyType::number},
      {kCloseGapsDistance, "Gap Distance", PropertyType::number},
      {kCloseGapsSmooth, "Smooth", PropertyType::boolean},
      {kTriangulateTargetCount, "Target Triangles", PropertyType::number},
      {kDelaunayDensity, "Density", PropertyType::number},
      {kFlowCopies, "Copies", PropertyType::number},
      {kFlowStrength, "Amplitude", PropertyType::number},
      {kFlowNormalOffset, "Normal Path Offset", PropertyType::number},
      {kFlowAlignment, "Placement", PropertyType::string},
      {kFlowSeed, "Placement Seed", PropertyType::number},
      {kFlowNoiseEnabled, "Noise", PropertyType::boolean},
      {kFlowWarpDetail, "Warp Detail", PropertyType::number},
      {kFlowProfileStart, "Profile Start", PropertyType::number},
      {kFlowProfileMiddle, "Profile Middle", PropertyType::number},
      {kFlowProfileEnd, "Profile End", PropertyType::number},
      {kConnectMaximumDistance, "Maximum Distance", PropertyType::number},
      {kConnectLinks, "Links", PropertyType::number},
      {kLoomConnection, "Connection", PropertyType::string},
      {kLoomSpline, "Spline", PropertyType::string},
      {kLoomClosed, "Close Curve", PropertyType::boolean},
      {kRopeStretchiness, "Stretchiness", PropertyType::number},
#define VECTO_SELECTION_OUTPUT(ID, LABEL) {"generate.output." #ID, LABEL, PropertyType::boolean},
#include "vecto/core/generated_selection_properties.inc"
#undef VECTO_SELECTION_OUTPUT
      {kGeometryOutput, "Output", PropertyType::string},
      {kGeneratePrimaryColor, "Primary Color", PropertyType::color},
      {kGenerateSecondaryColor, "Secondary Color", PropertyType::color},
      {kGenerateTertiaryColor, "Tertiary Color", PropertyType::color},
      {kClonerDistribution, "Distribution", PropertyType::string},
#include "cloner_property_definitions.inc"
#include "effector_field_property_definitions.inc"
      {kClonerRadialCount, "Count", PropertyType::number, {}, 0, kMaximumClonerCount},
      {kClonerRadialRadius, "Radius", PropertyType::number, {}, 0, 1.0e6},
      {kClonerRadialStartAngle, "Start Angle", PropertyType::number},
      {kClonerRadialEndAngle, "End Angle", PropertyType::number},
      {kPrimitiveWidth, "Width", PropertyType::number},
      {kPrimitiveHeight, "Height", PropertyType::number},
      {kPrimitiveRadius, "Radius", PropertyType::number},
      {kPrimitiveRoseNumerator, "Numerator (p)", PropertyType::number},
      {kPrimitiveRoseDenominator, "Denominator (q)", PropertyType::number},
      {kPrimitiveMaurerRoseN, "n", PropertyType::number},
      {kPrimitiveMaurerRoseD, "Step (d°)", PropertyType::number},
      {kPrimitiveLissajousFrequencyX, "X Frequency", PropertyType::number},
      {kPrimitiveLissajousFrequencyY, "Y Frequency", PropertyType::number},
      {kPrimitiveLissajousPhase, "Phase", PropertyType::number},
      {kPrimitiveHypocycloidCusps, "Cusps", PropertyType::number},
      {kPrimitiveHypocycloidLevels, "Levels", PropertyType::number},
      {kPrimitiveHypocycloidPhase, "Phase", PropertyType::number},
      {kPrimitiveFractalAlgorithm, "Algorithm", PropertyType::number},
      {kPrimitiveFractalOrder, "Order", PropertyType::number},
      {kPrimitiveInnerRadius, "Inner Radius", PropertyType::number},
      {kPrimitiveStartAngle, "Start Angle", PropertyType::number},
      {kPrimitiveSweepAngle, "Sweep Angle", PropertyType::number},
      {kPrimitivePointCount, "Points", PropertyType::number},
      {kPrimitiveCornerRadius, "Corner Radius", PropertyType::number},
      {kPrimitiveSize, "Size", PropertyType::number},
      {kPrimitiveTetrominoShape, "Shape", PropertyType::number, "I|O|T|S|Z|J|L"},
      {kPrimitiveInnerCornerRadius, "Inner Corner Radius", PropertyType::number},
      {kPrimitiveThickness, "Thickness", PropertyType::number},
      {kPrimitiveHeadLength, "Head Length", PropertyType::number},
      {kPrimitiveDoubleSided, "Double Sided", PropertyType::boolean},
      {kPrimitiveHoleRadius, "Hole Radius", PropertyType::number},
      {kPrimitiveTopWidth, "Top Width", PropertyType::number},
      {kPrimitiveSkew, "Skew / Offset", PropertyType::number},
      {kPrimitiveMaterialDisplacementScale, "Displacement Scale", PropertyType::number},
      {kPrimitiveMaterialDisplacementMidlevel, "Midlevel", PropertyType::number},
      {kPrimitiveSeed, "Seed", PropertyType::number},
      {kPrimitiveGridXSegments, "X Segments", PropertyType::number},
      {kPrimitiveGridYSegments, "Y Segments", PropertyType::number},
      {kPrimitiveGridSpacingX, "X Spacing", PropertyType::number},
      {kPrimitiveGridSpacingY, "Y Spacing", PropertyType::number},
      {kPrimitiveGridSpacingMode, "Spacing Mode", PropertyType::string, "per-step|end-point"},
      {kPrimitiveGridSpacingLinked, "Link Spacing", PropertyType::boolean},
      {kPrimitiveGridVerticalLines, "Vertical Lines", PropertyType::boolean},
      {kPrimitiveGridHorizontalLines, "Horizontal Lines", PropertyType::boolean},
      {kPrimitiveGridRandomOffsetX, "Random Move X", PropertyType::number},
      {kPrimitiveGridRandomOffsetY, "Random Move Y", PropertyType::number},
      {kPrimitiveGridRandomScale, "Random Scale", PropertyType::number},
      {kPrimitiveGridRandomScaleBias, "Scale Bias", PropertyType::number},
      {kPrimitiveGridRandomRotation, "Random Rotation", PropertyType::number},
      {kBaseStrokeColor, "Stroke Color", PropertyType::color},
      {kBaseStrokeWidth, "Stroke Width", PropertyType::number},
      {kBaseStrokeCap, "Stroke Cap", PropertyType::string},
    };
    for (auto& spec : result) if (spec.id == kPrimitiveFractalAlgorithm)
      for (const auto& algorithm : kFractalCurveDefinitions) {
        if (!spec.choices.empty()) spec.choices += '|';
        spec.choices += algorithm.name;
      }
    for (const auto& spec : pattern_grid_properties())
      result.push_back({spec.id, spec.label, spec.boolean ? PropertyType::boolean : PropertyType::number,
          std::string(spec.choices), spec.minimum, spec.maximum, spec.step});
    for (const auto& spec : qr_code_properties()) {
      const auto initial = spec.read(QrCodeIntent{});
      result.push_back({spec.id, spec.label, std::holds_alternative<double>(initial)
          ? PropertyType::number : std::holds_alternative<bool>(initial)
           ? PropertyType::boolean : PropertyType::string, std::string(spec.choices), spec.minimum, spec.maximum, spec.step});
    }
    for (const auto& spec : barcode_properties()) {
      const auto initial = spec.read(BarcodeIntent{});
      result.push_back({spec.id, spec.label, std::holds_alternative<double>(initial)
          ? PropertyType::number : std::holds_alternative<bool>(initial)
          ? PropertyType::boolean : std::holds_alternative<Color>(initial) ? PropertyType::color : PropertyType::string,
          std::string(spec.choices), spec.minimum, spec.maximum, spec.step});
      // Choice indices are the stored values, so Python and MCP can list them.
      auto& options = result.back().options;
      if (spec.id == "primitive.barcode.symbology") {
        for (const auto& type : barcode_symbologies()) {
          options.push_back({type.id, std::string(type.name), std::string(type.label)});
        }
      } else {
        std::int64_t index = 0;
        std::string_view rest = spec.choices;
        while (!rest.empty()) {
          const auto bar = rest.find('|');
          const std::string name(rest.substr(0, bar));
          options.push_back({index++, name, name});
          rest = bar == std::string_view::npos ? std::string_view{} : rest.substr(bar + 1);
        }
      }
    }
    for (const auto& spec : text_typography_properties())
      if (std::ranges::none_of(result, [&](const auto& d) { return d.id == spec.id; }))
        result.push_back({spec.id, spec.label, std::holds_alternative<double>(spec.initial)
            ? PropertyType::number : std::holds_alternative<bool>(spec.initial)
            ? PropertyType::boolean : PropertyType::string});
    for (const auto& spec : text_effector_properties())
      result.push_back({spec.id, spec.label, std::holds_alternative<double>(spec.initial)
          ? PropertyType::number : std::holds_alternative<bool>(spec.initial)
          ? PropertyType::boolean : std::holds_alternative<Color>(spec.initial) ? PropertyType::color : PropertyType::string});
    for (const auto& spec : kPerspectiveNumbers)
      result.push_back({spec.property, spec.label, PropertyType::number, {}, spec.low, spec.high, spec.step});
    result.push_back({"perspective.mode", "Perspective", PropertyType::string, "one-point|two-point|three-point"});
    result.push_back({"perspective.orientation", "Plane", PropertyType::string, "XY|ZY|XZ"});
    result.push_back({"perspective.facing", "Reverse Facing", PropertyType::boolean});
    for (const auto& spec : kPatternNumbers)
      result.push_back({spec.property, spec.label, PropertyType::number, {}, spec.low, spec.high, spec.step});
    result.push_back({"pattern.quality", "Quality", PropertyType::string, "1x|2x|3x|4x"});
    result.push_back({kLivePaintGap, "Gap Size", PropertyType::number, {}, 0, kLivePaintMaximumGap, 1});
    result.push_back({kLivePaintExpand, "Expand", PropertyType::number, {}, 0, kLivePaintMaximumExpand, .1});
    result.push_back({"pattern.lattice", "Lattice", PropertyType::string, "grid|brick|half-drop"});
    result.push_back({"pattern.output", "Output", PropertyType::string, "fill-artboard|columns-rows|single-tile|hidden"});
    result.push_back({kSpatialEnabled, "3D", PropertyType::boolean});
    result.push_back({kCameraProjection, "Projection", PropertyType::string, "perspective|orthographic"});
    result.push_back({kCameraDepthOfField, "Depth of Field", PropertyType::boolean});
    result.push_back({kCameraLensModel, "Lens Model", PropertyType::string, "brown-conrady-1|fisheye-equidistant-1|fisheye-equisolid-1"});
    result.push_back({kCameraBokeh, "Bokeh", PropertyType::string, "gaussian|aperture"});
    for (const auto& spec : kSpatialNumbers)
      result.push_back({spec.id, spec.label, PropertyType::number, {}, spec.minimum, spec.maximum, 1});
    for (const auto& spec : kCameraNumbers)
      result.push_back({.id = spec.id, .label = spec.label, .type = PropertyType::number, .minimum = spec.minimum,
                        .maximum = spec.maximum, .step = spec.step,
                        .decimals = camera_distortion_property(spec.id) ? (spec.step < .001 ? 5 : 4)
                            : spec.step >= 1 && spec.held ? 0 : 2});
    result.push_back({kBoneLength, "Length", PropertyType::number, {}, 1e-3, kMaximumBoneLength, 1});
    for (const auto& spec : kBoneNumbers)
      result.push_back({spec.id, spec.label, PropertyType::number, {}, spec.minimum, spec.maximum, spec.step});
    for (const auto& spec : kBoneBooleans) result.push_back({spec.id, spec.label, PropertyType::boolean});
    // 3D solid tags (solid_intent.hpp), in the 3D tab's section order.
    const auto solid_choice = [&](std::string_view id, std::string_view label, std::vector<PropertyChoice> options) {
      result.push_back({.id = id, .label = label, .type = PropertyType::string, .options = std::move(options),
                        .section = "Modeling"});
    };
    const auto solid_number = [&](std::string_view id, std::string_view label, std::string_view section,
                                  double step, int decimals, std::string_view unit = {}) {
      const auto& spec = *std::ranges::find(kSolidNumbers, id, &SolidNumber::id);
      result.push_back({.id = id, .label = label, .type = PropertyType::number, .minimum = spec.minimum,
                        .maximum = spec.maximum, .step = step, .decimals = decimals, .unit = unit, .section = section});
    };
    solid_choice(kSolidMode, "Mode", {{0, "extrude", "3D Extrude"}, {1, "inflate", "Inflate"}});
    solid_choice(kSolidDirection, "Direction", {{0, "forward", "Forward"}, {1, "both", "Both"}});
    solid_number(kSolidDepth, "Depth", "Modeling", 1, 2);
    solid_number(kSolidBevelRadius, "Bevel Radius", "Modeling", 1, 2);
    solid_number(kSolidInflateAmount, "Inflate Amount", "Modeling", 1, 2);
    solid_choice(kSolidSmoothing, "Smoothing", {{0, "angle", "Angle Weighted"}, {1, "area", "Area Weighted"},
                                                {2, "angle_area", "Angle and Area Weighted"},
                                                {3, "square_area", "Squared Area Weighted"}});
    result.push_back({.id = kSolidAngleLimit, .label = "Angle Limit", .type = PropertyType::boolean, .section = "Modeling"});
    solid_number(kSolidSmoothingAngle, "Smoothing Angle", "Modeling", 1, 1, "°");
    result.push_back({.id = kSolidBaseColor, .label = "Base Color", .type = PropertyType::color, .section = "Material"});
    result.push_back({.id = kSolidReceiveShadows, .label = "Receive Shadows", .type = PropertyType::boolean,
                      .section = "Material"});
    solid_number(kSolidRoughness, "Roughness", "Material", 0.01, 2);
    solid_number(kSolidMetalness, "Metalness", "Material", 0.01, 2);
    solid_number(kSolidCoat, "Coat", "Material", 0.01, 2);
    solid_number(kSolidTransmission, "Transmission", "Material", 0.01, 2);
    solid_number(kSolidIor, "IOR", "Material", 0.01, 3);
    solid_number(kSolidSubsurfaceWeight, "Subsurface", "Material", 0.01, 2);
    solid_number(kSolidSubsurfaceRadius, "Subsurface Radius", "Material", 1, 2);
    solid_number(kSolidAoStrength, "AO Strength", "Ambient Occlusion", 0.01, 2);
    solid_number(kSolidAoRadius, "AO Radius", "Ambient Occlusion", 1, 2);
    // Ray visibility (ray_visibility_intent.hpp), as the last section.
    for (const auto& flag : kRayVisibilityFlags)
      result.push_back({.id = flag.solid_id, .label = flag.label, .type = PropertyType::boolean,
                        .section = "Visibility"});
    // Shadow catchers (plane_intent.hpp), in the 3D tab's section order.
    const auto plane_number = [&](std::string_view id, std::string_view label, std::string_view section,
                                  double step, int decimals) {
      const auto& spec = *std::ranges::find(kPlaneNumbers, id, &SolidNumber::id);
      result.push_back({.id = id, .label = label, .type = PropertyType::number, .minimum = spec.minimum,
                        .maximum = spec.maximum, .step = step, .decimals = decimals, .section = section});
    };
    plane_number(kPlaneWidth, "Width", "Shadow Catcher", 1, 2);
    plane_number(kPlaneHeight, "Height", "Shadow Catcher", 1, 2);
    plane_number(kPlaneOpacity, "Opacity", "Shadow Catcher", 0.01, 2);
    result.push_back({.id = kPlaneShadowsOnTransparent, .label = "Shadows on Transparent Areas",
                      .type = PropertyType::boolean, .section = "Shadow Catcher"});
    result.push_back({.id = kPlaneBaseColor, .label = "Base Color", .type = PropertyType::color,
                      .section = "Catcher Material"});
    plane_number(kPlaneRoughness, "Roughness", "Catcher Material", 0.01, 2);
    plane_number(kPlaneMetalness, "Metalness", "Catcher Material", 0.01, 2);
    plane_number(kPlaneCoat, "Coat", "Catcher Material", 0.01, 2);
    plane_number(kPlaneTransmission, "Transmission", "Catcher Material", 0.01, 2);
    plane_number(kPlaneIor, "IOR", "Catcher Material", 0.01, 3);
    plane_number(kPlaneSubsurfaceWeight, "Subsurface", "Catcher Material", 0.01, 2);
    plane_number(kPlaneSubsurfaceRadius, "Subsurface Radius", "Catcher Material", 1, 2);
    plane_number(kPlaneAoStrength, "AO Strength", "Catcher Ambient Occlusion", 0.01, 2);
    plane_number(kPlaneAoRadius, "AO Radius", "Catcher Ambient Occlusion", 1, 2);
    // Area lights (area_light_intent.hpp), in the 3D tab's section order.
    const auto light_number = [&](std::string_view id, std::string_view label, double step, int decimals,
                                  std::string_view unit = {}) {
      const auto& spec = *std::ranges::find(kAreaLightNumbers, id, &SolidNumber::id);
      result.push_back({.id = id, .label = label, .type = PropertyType::number, .minimum = spec.minimum,
                        .maximum = spec.maximum, .step = step, .decimals = decimals, .unit = unit,
                        .section = "Area Light"});
    };
    result.push_back({.id = kAreaLightColor, .label = "Color", .type = PropertyType::color, .section = "Area Light"});
    light_number(kAreaLightPower, "Power", 1, 1, " W");
    light_number(kAreaLightWidth, "Width", 1, 2);
    light_number(kAreaLightHeight, "Height", 1, 2);
    light_number(kAreaLightSpread, "Spread", 1, 1, "°");
    result.push_back({.id = kAreaLightScrim, .label = "Scrim", .type = PropertyType::boolean, .section = "Area Light"});
    light_number(kAreaLightFeather, "Feather", 1, 1, "%");
    light_number(kAreaLightTiltHorizontal, "Tilt Horizontal", 1, 1, "°");
    light_number(kAreaLightTiltVertical, "Tilt Vertical", 1, 1, "°");
    // Mask objects (mask_object.hpp), in the Mask page's order.
    const auto mask_choice = [&](std::string_view id, std::string_view label, std::vector<PropertyChoice> options) {
      result.push_back({.id = id, .label = label, .type = PropertyType::string, .options = std::move(options),
                        .section = "Mask"});
    };
    result.push_back({.id = kMaskObjectSource, .label = "Source", .type = PropertyType::string, .section = "Mask"});
    mask_choice(kMaskObjectStage, "Source Stage", {{0, "pre_fx", "Pre-FX appearance"}, {1, "final_output", "Final output"}});
    mask_choice(kMaskObjectInterpretation, "Interpretation",
                {{0, "alpha", "Alpha"}, {1, "luminance", "Luminance"}, {2, "cryptomatte", "Cryptomatte"},
                 {3, "red", "Red"}, {4, "green", "Green"}, {5, "blue", "Blue"}});
    result.push_back({.id = kMaskObjectMattes, .label = "Mattes", .type = PropertyType::string, .section = "Mask"});
    mask_choice(kMaskObjectOperation, "Combine", {{0, "intersect", "Intersect"}, {1, "union", "Add / Union"},
                                                 {2, "subtract", "Subtract"}, {3, "difference", "Difference"}});
    result.push_back({.id = kMaskObjectStrength, .label = "Strength", .type = PropertyType::number, .minimum = 0,
                      .maximum = 1, .step = 0.01, .decimals = 1, .display_scale = 100, .unit = "%", .section = "Mask"});
    result.push_back({.id = kMaskObjectFeather, .label = "Feather", .type = PropertyType::number, .minimum = 0,
                      .maximum = 10000, .step = 1, .decimals = 1, .section = "Mask"});
    result.push_back({.id = kMaskObjectInvert, .label = "Invert", .type = PropertyType::boolean, .section = "Mask"});
    result.push_back({.id = kMaskObjectPremultiplied, .label = "Premultiplied content", .type = PropertyType::boolean,
                      .section = "Mask"});
    mask_choice(kMaskObjectFollow, "Position", {{0, "parent", "Follow parent"}, {1, "source", "Stay with source"}});
    // Group Blend Math (PASS-001), on the Null page.
    result.push_back({.id = kGroupBlendMath, .label = "Blend Math", .type = PropertyType::string,
                      .options = {{0, "document", "Document"}, {1, "linear", "Linear"}}, .section = "Null"});
    // Null rig shapes (null_display.hpp), in the Null page's order.
    result.push_back({.id = kNullShape, .label = "Shape", .type = PropertyType::string, .options = {
        {0, "none", "None"}, {1, "point", "Point"}, {2, "cross", "Cross"}, {3, "crosshair", "Crosshair"},
        {4, "circle", "Circle"}, {5, "square", "Square"}, {6, "diamond", "Diamond"}, {7, "triangle", "Triangle"},
        {8, "hexagon", "Hexagon"}, {9, "star", "Star"}, {10, "arrow", "Arrow"}, {11, "double_arrow", "Double Arrow"},
        {12, "four_arrows", "Four Arrows"}, {13, "rotate_arrow", "Rotate Arrow"}, {14, "eye", "Eye"},
        {15, "pin", "Pin"}, {16, "numeric", "Numeric"}, {17, "slider", "Slider"}, {18, "region", "2D Region"}},
        .section = "Rig Shape"});
    const auto null_number = [&](std::string_view id, std::string_view label, double step, int decimals,
                                 std::string_view unit = {}) {
      const auto& spec = *std::ranges::find(kNullDisplayNumbers, id, &NullDisplayNumber::id);
      result.push_back({.id = id, .label = label, .type = PropertyType::number, .minimum = spec.minimum,
                        .maximum = spec.maximum, .step = step, .decimals = decimals, .unit = unit,
                        .section = "Rig Shape"});
    };
    null_number(kNullSize, "Size", 1, 1);
    null_number(kNullAspect, "Aspect Ratio", 0.05, 2);
    null_number(kNullRotation, "Rotation", 1, 1, "°");
    result.push_back({.id = kNullColor, .label = "Color", .type = PropertyType::color, .section = "Rig Shape"});
    null_number(kNullLineWidth, "Line Width", 0.25, 2, " px");
    result.push_back({.id = kNullFill, .label = "Fill", .type = PropertyType::boolean, .section = "Rig Shape"});
    result.push_back({.id = kNullValue, .label = "Value", .type = PropertyType::string, .options = {
        {0, "position_x", "Position X"}, {1, "position_y", "Position Y"}, {2, "rotation", "Rotation"},
        {3, "scale_x", "Scale X (%)"}, {4, "scale_y", "Scale Y (%)"}}, .section = "Rig Shape"});
    null_number(kNullDecimals, "Decimals", 1, 0);
    // Slider and 2D Region controls.
    null_number(kNullControlX, "Value X", 0.01, 2);
    null_number(kNullControlY, "Value Y", 0.01, 2);
    null_number(kNullMinimumX, "Minimum X", 0.1, 2);
    null_number(kNullMaximumX, "Maximum X", 0.1, 2);
    null_number(kNullMinimumY, "Minimum Y", 0.1, 2);
    null_number(kNullMaximumY, "Maximum Y", 0.1, 2);
    null_number(kNullNeutralX, "Neutral X", 0.01, 2);
    null_number(kNullNeutralY, "Neutral Y", 0.01, 2);
    null_number(kNullStep, "Step", 0.01, 2);
    // Paper Cleanup of scanned Drawing Layers (drawing_scan.hpp), in the Scan page's order.
    result.push_back({.id = kScanCleanup, .label = "Paper Cleanup", .type = PropertyType::boolean, .section = "Scan",
                      .tooltip = "Clean the scans live; the scan files are never changed"});
    result.push_back({.id = kScanPaper, .label = "Paper", .type = PropertyType::number, .minimum = 0, .maximum = 1,
                      .step = 1, .decimals = 1, .display_scale = 100, .unit = "%", .section = "Scan",
                      .tooltip = "White point: paper at least this bright becomes white"});
    result.push_back({.id = kScanInk, .label = "Ink", .type = PropertyType::number, .minimum = 0, .maximum = 1,
                      .step = 1, .decimals = 1, .display_scale = 100, .unit = "%", .section = "Scan",
                      .tooltip = "Black point: lines at most this dark become solid"});
    result.push_back({.id = kScanRemovePaper, .label = "Remove Paper", .type = PropertyType::boolean, .section = "Scan",
                      .tooltip = "Make the paper transparent; coloured lines keep their hue"});
    append_particle_3d_property_definitions(result);
    append_layer_3d_property_definitions(result);
    present_properties(result);
    return result;
  }();
