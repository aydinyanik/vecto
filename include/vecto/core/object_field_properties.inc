// fragment-kind: table
// Animatable Object Field settings (docs/features/object-field.md section 8). The
// Objects list is a structural reference list and is not animatable.
VECTO_OBJECT_FIELD_CHOICE("field.object.attribute", attribute, "Attribute", ObjectFieldAttribute)
VECTO_OBJECT_FIELD_CHOICE("field.object.component", component, "Component", ObjectFieldComponent)
VECTO_OBJECT_FIELD_CHOICE("field.object.space", space, "Space", ObjectFieldSpace)
VECTO_OBJECT_FIELD_CHOICE("field.object.coordinates", coordinates, "Coordinates", ObjectFieldCoordinates)
VECTO_OBJECT_FIELD_CHOICE("field.object.hierarchy", hierarchy, "Hierarchy", ObjectFieldHierarchy)
VECTO_OBJECT_FIELD_CHOICE("field.object.overlap", overlap, "Overlap", ObjectFieldOverlap)
VECTO_OBJECT_FIELD_CHOICE("field.object.outside", outside, "Outside", ObjectFieldOutside)
VECTO_OBJECT_FIELD_NUMBER("field.object.radius", radius, "Radius", 0.0, 1000000.0, 1.0)
VECTO_OBJECT_FIELD_NUMBER("field.object.blur", blur, "Blur", 0.0, 1000000.0, 1.0)
VECTO_OBJECT_FIELD_NUMBER("field.object.reference_frame", reference_frame, "Reference Frame", -1000000.0, 1000000.0, 1.0)
VECTO_OBJECT_FIELD_NUMBER("field.object.input_low", input_low, "Input Min", -1000000000.0, 1000000000.0, 1.0)
VECTO_OBJECT_FIELD_NUMBER("field.object.input_high", input_high, "Input Max", -1000000000.0, 1000000000.0, 1.0)
