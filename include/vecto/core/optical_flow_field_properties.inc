// fragment-kind: table
// Animatable Optical Flow Field settings. Analysis inputs (OpticalFlowAnalysisSettings)
// are not animatable: each keyed value would need its own analysis of the clip.
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.mode", mode, "Mode", OpticalFlowMode)
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.output", output, "Output", OpticalFlowOutput)
VECTO_OPTICAL_FLOW_NUMBER("field.optical_flow.gain", gain, "Gain", -10.0, 10.0, 0.01)
VECTO_OPTICAL_FLOW_NUMBER("field.optical_flow.full_magnitude", full_magnitude, "Full Magnitude", 0.01, 100000.0, 1.0)
VECTO_OPTICAL_FLOW_NUMBER("field.optical_flow.deadzone", deadzone, "Deadzone", 0.0, 64.0, 0.1)
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.camera_motion", camera_motion, "Camera Motion", OpticalFlowCameraMotion)
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.time_base", time_base, "Time Base", OpticalFlowTimeBase)
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.map", map, "Map", OpticalFlowMap)
VECTO_OPTICAL_FLOW_CHOICE("field.optical_flow.lost_content", lost_content, "Lost Content", OpticalFlowLostContent)
