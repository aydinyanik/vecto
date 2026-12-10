#pragma once
// Calibration target detection (TRACK-004 T4b; private to src/motion_analysis): OpenCV calib3d finds a
// checkerboard (the sector-based detector on a downscaled copy, the quad detector's fast check as the
// fallback) or a circle grid (findCirclesGrid), then every point is refined at full resolution (cornerSubPix; an
// intensity centroid for circles). A frame is rejected when the whole target is not found, when its
// edges are too wide (estimateChessboardSharpness; the same 10-90 % transition width between
// neighbouring circles) or when the order is not a plausible front view (lens_calibration.hpp).
// Circle centres: darkness centroids in a window sized from the distance to the nearest circle (dots touching
// the frame's edge are refused). Points are returned in the project's pixel-centre convention (+0.5).
#include "vecto/core/lens_calibration.hpp"

namespace vecto::core { struct ImagePixels; }
namespace vecto::motion_analysis {
[[nodiscard]] core::CalibrationFrameDetection detect_calibration_target(const core::ImagePixels&, const core::CalibrationTarget&);
// Its working memory at most (bytes, an estimate): the larger of the conversion from half floats when the
// frame carries no analysis luminance (float RGBA, luminance and alpha planes) and the detection (the 8-bit
// frame, the downscaled copy and the detectors' buffers on it, about 48 bytes per pixel of that copy).
[[nodiscard]] std::size_t calibration_detection_bytes(std::uint32_t width, std::uint32_t height, bool luma) noexcept;
} // namespace vecto::motion_analysis
