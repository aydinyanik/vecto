// Existing authored parameters. Target routing additionally validates retained
// companion keys; references and lattice topology use separate contracts.
VECTO_PARAMETER_CHOICE(kDeformerTargets, targets, deformer_targets_name, parse_deformer_targets, true)
VECTO_PARAMETER_NUMBER(kFitCurveStrength, fit_curve.strength, 0.0, 100.0, kind == Kind::fit_curve)
VECTO_PARAMETER_NUMBER(kFitCurvePreservation, fit_curve.preservation, 0.0, 100.0, kind == Kind::fit_curve)
VECTO_PARAMETER_NUMBER(kFitCurveSmoothing, fit_curve.smoothing, 0.0, 1'000'000.0, kind == Kind::fit_curve)
VECTO_PARAMETER_NUMBER(kFitCurveOffset, fit_curve.offset, 0.0, 1.0, kind == Kind::fit_curve)
VECTO_PARAMETER_BOOL(kFitCurveAutoCage, fit_curve.auto_cage, kind == Kind::fit_curve)
VECTO_PARAMETER_NUMBER(kBendStrength, strength, -limit, limit, kind == Kind::bend || kind == Kind::twist)
VECTO_PARAMETER_NUMBER(kBendWidth, width, positive, limit,
                       kind != Kind::spline && kind != Kind::rig_binding)
VECTO_PARAMETER_NUMBER(kBendHeight, height, positive, limit,
                       kind != Kind::spline && kind != Kind::rig_binding)
VECTO_PARAMETER_NUMBER(kBendStart, start, 0.0, 1.0, kind == Kind::bend || kind == Kind::spline || kind == Kind::curl)
VECTO_PARAMETER_NUMBER(kBendEnd, end, 0.0, 1.0, kind == Kind::bend || kind == Kind::spline || kind == Kind::curl)
VECTO_PARAMETER_CHOICE(kBendAxis, axis, bend_axis_name, parse_bend_axis, true)
VECTO_PARAMETER_CHOICE(kBendMode, mode, bend_mode_name, parse_bend_mode, kind == Kind::bend)
VECTO_PARAMETER_CHOICE(kDeformerSpaceMode, space_mode, deformer_space_mode_name, parse_deformer_space_mode, kind == Kind::wave)
VECTO_PARAMETER_NUMBER(kDeformerAmplitude, amplitude, -limit, limit, kind == Kind::wave)
VECTO_PARAMETER_NUMBER(kDeformerFrequency, frequency, 0.0, limit, kind == Kind::wave)
VECTO_PARAMETER_NUMBER(kDeformerPhase, phase, -limit, limit, kind == Kind::wave)
VECTO_PARAMETER_NUMBER(kDeformerAmount, amount, -limit, limit, kind == Kind::taper || kind == Kind::bulge_pinch)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[0], envelope_corners[0].x, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[1], envelope_corners[0].y, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[2], envelope_corners[1].x, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[3], envelope_corners[1].y, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[4], envelope_corners[2].x, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[5], envelope_corners[2].y, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[6], envelope_corners[3].x, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kEnvelopeCornerProperties[7], envelope_corners[3].y, -limit, limit, kind == Kind::envelope)
VECTO_PARAMETER_CHOICE(kEnvelopeCoordinateMode, envelope_coordinate_mode, envelope_coordinate_mode_name, parse_envelope_coordinate_mode, kind == Kind::envelope)
VECTO_PARAMETER_CHOICE(kEnvelopeInterpolation, envelope_interpolation, envelope_interpolation_name, parse_envelope_interpolation, kind == Kind::envelope)
VECTO_PARAMETER_NUMBER(kPerspectiveHorizontal, perspective_horizontal, -limit, limit, kind == Kind::perspective)
VECTO_PARAMETER_NUMBER(kPerspectiveVertical, perspective_vertical, -limit, limit, kind == Kind::perspective)
VECTO_PARAMETER_NUMBER(kNoiseStrength, noise_strength, -1e6, 1e6, kind == Kind::noise)
VECTO_PARAMETER_NUMBER(kNoiseOffset, noise_offset, -0.5, 0.5, kind == Kind::noise)
VECTO_PARAMETER_CHOICE(kNoiseDirection, noise_direction_mode, noise_direction_name, parse_noise_direction, kind == Kind::noise)
VECTO_PARAMETER_NUMBER(kNoiseAngle, noise_direction, -limit, limit, kind == Kind::noise)
VECTO_PARAMETER_INTEGER(kNoiseIterations, noise_iterations, 1, 128, kind == Kind::noise)
VECTO_PARAMETER_NUMBER(kSplineOffset, spline_offset, -limit, limit, kind == Kind::spline)
VECTO_PARAMETER_CHOICE(kSplineFitMode, spline_fit, spline_fit_mode_name, parse_spline_fit_mode, kind == Kind::spline)
VECTO_PARAMETER_CHOICE(kSplineBoundaryMode, spline_boundary, spline_boundary_mode_name, parse_spline_boundary_mode, kind == Kind::spline)
VECTO_PARAMETER_BOOL(kSplineOrient, spline_orient, kind == Kind::spline)
VECTO_PARAMETER_BOOL(kSplineReverse, spline_reverse, kind == Kind::spline)
VECTO_PARAMETER_BOOL(kSplineStretchToRail, spline_stretch_to_rail, kind == Kind::spline)
VECTO_PARAMETER_BOOL(kSplineAlignBaseline, spline_align_baseline, kind == Kind::spline)
VECTO_PARAMETER_NUMBER(kSplineScale, spline_scale, -limit, limit, kind == Kind::spline)
VECTO_PARAMETER_NUMBER(kSplineRotation, spline_rotation, -360000.0, 360000.0, kind == Kind::spline)
VECTO_PARAMETER_NUMBER(kSplineNormalOffset, spline_normal_offset, -limit, limit, kind == Kind::spline)
VECTO_PARAMETER_BOOL(kCurlStartEnabled, curl_start, kind == Kind::curl)
VECTO_PARAMETER_BOOL(kCurlEndEnabled, curl_end, kind == Kind::curl)
VECTO_PARAMETER_BOOL(kCurlStartFlip, curl_start_flip, kind == Kind::curl)
VECTO_PARAMETER_BOOL(kCurlEndFlip, curl_end_flip, kind == Kind::curl)
VECTO_PARAMETER_NUMBER(kCurlOffset, curl_offset, -256.0, 256.0, kind == Kind::curl)
VECTO_PARAMETER_CHOICE(kCurlDistribution, curl_distribution, range_distribution_name, parse_range_distribution, kind == Kind::curl)
VECTO_PARAMETER_NUMBER(kCurlCoil, curl_coil, 0.0, 1.0, kind == Kind::curl)
VECTO_PARAMETER_NUMBER(kSliceExtendDistance, slice_extend.distance, -1e6, 1e6, kind == Kind::slice_extend)
VECTO_PARAMETER_NUMBER(kSliceExtendBlendWidth, slice_extend.blend_width, 0.0, 1e6, kind == Kind::slice_extend)
VECTO_PARAMETER_NUMBER(kSliceExtendGap, slice_extend.minimum_gap, 0.0, 1e6, kind == Kind::slice_extend)
VECTO_PARAMETER_NUMBER(kSliceExtendSoftLimit, slice_extend.soft_limit, 0.0, 1e6, kind == Kind::slice_extend)
VECTO_PARAMETER_CHOICE(kSliceExtendOverlap, slice_extend.overlap, slice_overlap_name, parse_slice_overlap, kind == Kind::slice_extend)
VECTO_PARAMETER_BOOL(kSliceExtendSymmetric, slice_extend.symmetric, kind == Kind::slice_extend)
VECTO_PARAMETER_BOOL(kSliceExtendReverse, slice_extend.reverse, kind == Kind::slice_extend)
VECTO_PARAMETER_BOOL(kSliceExtendEnds, slice_extend.extend_ends, kind == Kind::slice_extend)
VECTO_PARAMETER_BOOL(kSliceExtendSmooth, slice_extend.smooth, kind == Kind::slice_extend)
VECTO_PARAMETER_NUMBER(kRigBindingInfluence, rig_binding.influence, 0.0, 1.0, kind == Kind::rig_binding)
// The width taper runs along a Curve Follow route; Weighted has no centerline.
VECTO_PARAMETER_NUMBER(kRigBindingStartWidth, rig_binding.start_width, 0.0, 10.0,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::curve_follow)
VECTO_PARAMETER_NUMBER(kRigBindingEndWidth, rig_binding.end_width, 0.0, 10.0,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::curve_follow)
// Delta Mush settings stay stored when the method switches; they act only on Weighted.
VECTO_PARAMETER_BOOL(kRigBindingDeltaMush, rig_binding.delta_mush,
                     kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::weighted)
VECTO_PARAMETER_NUMBER(kRigBindingMushAmount, rig_binding.mush_amount, 0.0, 1.0,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::weighted)
VECTO_PARAMETER_NUMBER(kRigBindingMushRadius, rig_binding.mush_radius, kMinimumRigMushRadius, kMaximumRigMushRadius,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::weighted)
// The Mesh method's mesh and solver.
VECTO_PARAMETER_INTEGER(kRigMeshTriangles, rig_binding.triangles, kMinimumPuppetTriangles, kMaximumPuppetTriangles,
                        kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::mesh)
VECTO_PARAMETER_NUMBER(kRigMeshExpansion, rig_binding.expansion, 0.0, kMaximumPuppetExpansion,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::mesh)
VECTO_PARAMETER_INTEGER(kRigMeshRefinement, rig_binding.refinement, 1, kMaximumPuppetRefinement,
                        kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::mesh)
VECTO_PARAMETER_CHOICE(kRigMeshEngine, rig_binding.engine, puppet_engine_name, parse_puppet_engine,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::mesh)
VECTO_PARAMETER_CHOICE(kRigMeshMode, rig_binding.mesh_mode, puppet_mesh_mode_name, parse_puppet_mesh_mode,
                       kind == Kind::rig_binding && value.rig_binding.method == RigBindingMethod::mesh)
