#pragma once
// Installs the Ceres camera solver (camera_solver.cpp) as the application's CameraSolver, and the
// target lens calibration (lens_calibrator_adapter.cpp; TRACK-004 T4b) as its LensCalibrator.
namespace vecto::motion_analysis {
void install_ceres_camera_solver();
void install_lens_calibrator_adapter();
} // namespace vecto::motion_analysis
