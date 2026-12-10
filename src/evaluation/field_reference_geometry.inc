// A Closed Path Field reads its source as closed shapes; otherwise only as curves.
Reference path_field_reference(const CanonicalPath& path, AffineTransform relative, const FieldIntent& field) {
  return build_reference(path, relative, field.path_closed, field.path_closed);
}
