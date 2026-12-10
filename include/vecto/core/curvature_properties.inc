// fragment-kind: table
// Animatable curvature analysis settings shared by the Curvature Field
// ("field.curvature.<suffix>") and the Curvature Fill material
// (docs/slices/CURV-001-curvature-proximity-field.md section 2). Ranges are stored
// units; SCALE converts them to displayed units (100: a percentage). The Sources and
// Occluders lists are structural reference lists and are not animatable.
VECTO_CURVATURE_CHOICE("mode", mode, "Normals", CurvatureMode)
VECTO_CURVATURE_NUMBER("occlusion_distance", occlusion_distance, "Distance", 0.0, 100000.0, 1.0)
VECTO_CURVATURE_NUMBER("spread", spread, "Spread", 0.0, 1.0, 1.0)
VECTO_CURVATURE_CHOICE("side", side, "Side", CurvatureSide)
VECTO_CURVATURE_NUMBER("falloff", falloff, "Falloff", 0.1, 8.0, 1.0)
VECTO_CURVATURE_NUMBER("threshold", threshold, "Threshold", 0.0, 1.0, 100.0)
VECTO_CURVATURE_NUMBER("concave_strength", concave_strength, "Concave Strength", 0.0, 4.0, 100.0)
VECTO_CURVATURE_NUMBER("convex_strength", convex_strength, "Convex Strength", 0.0, 4.0, 100.0)
VECTO_CURVATURE_NUMBER("bias", bias, "Bias", 0.0, 100000.0, 1.0)
VECTO_CURVATURE_CHOICE("occlusion_sources", occlusion_sources, "Occlusion Sources", CurvatureOcclusionSources)
