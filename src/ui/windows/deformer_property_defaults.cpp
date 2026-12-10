#include "deformer_property_defaults.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/envelope_coordinates.hpp"

namespace vecto::ui::windows {

std::optional<core::PropertyValue> deformer_choice_default(std::string_view id) {
  using namespace core;
  const BendIntent d;
  if (id == kNodeEnabled) return d.enabled;
  if (id == kBendAxis) return std::string{bend_axis_name(d.axis)};
  if (id == kBendMode) return std::string{bend_mode_name(d.mode)};
  if (id == kDeformerSpaceMode) return std::string{deformer_space_mode_name(d.space_mode)};
  if (id == kWaveWaveform) return std::string{wave_waveform_name(d.wave.waveform)};
  if (id == kWaveBias) return std::string{wave_bias_name(d.wave.bias)};
  if (id == kWaveWholeCycles) return d.wave.whole_cycles;
  if (id == kNoiseDirection) return std::string{noise_direction_name(d.noise_direction_mode)};
  if (id == kEnvelopeCoordinateMode) return std::string{envelope_coordinate_mode_name(d.envelope_coordinate_mode)};
  if (id == kEnvelopeInterpolation) return std::string{envelope_interpolation_name(d.envelope_interpolation)};
  if (id == kCurlDistribution) return std::string{range_distribution_name(d.curl_distribution)};
  if (id == kSplineReference || id == kSplineRailReference) return std::string{};
  if (id == kSplineOrient) return d.spline_orient;
  if (id == kSplineReverse) return d.spline_reverse;
  if (id == kSplineFitMode) return std::string(spline_fit_mode_name(d.spline_fit));
  if (id == kSplineBoundaryMode) return std::string(spline_boundary_mode_name(d.spline_boundary));
  if (id == kSplineStretchToRail) return d.spline_stretch_to_rail;
  if (id == kSplineAlignBaseline) return d.spline_align_baseline;
  if (id == kSpirographRotatingPen) return d.spirograph.rotating_pen;
  if (id == kGridSnapFuse) return d.grid_snap_fuse;
  if (id == kSliceExtendCutters) return std::string{};
  if (id == kFitCurveBoundary) return std::string{};
  if (id == kFitCurveAutoCage) return d.fit_curve.auto_cage;
  if (id == kSliceExtendOverlap) return std::string(slice_overlap_name(d.slice_extend.overlap));
  if (id == kSliceExtendSymmetric) return d.slice_extend.symmetric;
  if (id == kSliceExtendReverse) return d.slice_extend.reverse;
  if (id == kSliceExtendEnds) return d.slice_extend.extend_ends;
  if (id == kSliceExtendSmooth) return d.slice_extend.smooth;
  if (id == kSpirographAlignment) return std::string(spirograph_alignment_name(d.spirograph.alignment));
  if (id == kCurlStartEnabled) return d.curl_start;
  if (id == kCurlConnectedNetwork) return d.curl_connected_network;
  if (id == kCurlEndEnabled) return d.curl_end;
  if (id == kCurlStartFlip) return d.curl_start_flip;
  if (id == kCurlEndFlip) return d.curl_end_flip;
  if (id == kRigBindingDeltaMush) return d.rig_binding.delta_mush;
  if (id == kRigMeshEngine) return std::string{puppet_engine_name(d.rig_binding.engine)};
  if (id == kRigMeshMode) return std::string{puppet_mesh_mode_name(d.rig_binding.mesh_mode)};
  // Affects has kind-dependent defaults; the Editor handles that batch without
  // temporarily replacing the user's heterogeneous selection.
  return std::nullopt;
}

}  // namespace vecto::ui::windows
