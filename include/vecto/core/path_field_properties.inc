// fragment-kind: table
// Animatable Path Field curve-data settings (path_field_settings.hpp).
VECTO_PATH_DATA_CHOICE("field.path_data.output", output, "Output", PathFieldOutput)
VECTO_PATH_DATA_CHOICE("field.path_data.component", component, "Component", ObjectFieldComponent)
VECTO_PATH_DATA_CHOICE("field.path_data.space", space, "Space", ObjectFieldSpace)
VECTO_PATH_DATA_NUMBER("field.path_data.inner_radius", inner_radius, "Inner Radius", 0.0, 1000000.0, 1.0)
VECTO_PATH_DATA_NUMBER("field.path_data.input_low", input_low, "Input Min", -1000000000.0, 1000000000.0, 1.0)
VECTO_PATH_DATA_NUMBER("field.path_data.input_high", input_high, "Input Max", -1000000000.0, 1000000000.0, 1.0)
