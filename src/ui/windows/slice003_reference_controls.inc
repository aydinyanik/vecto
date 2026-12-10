  ObjectReferencePicker* reference_picker(std::string_view property, QString label,
      const std::function<std::optional<core::Uuid>(QPoint)>& object_at);

  void refresh_reference(ObjectReferencePicker* field, const core::PropertyDescriptor* value);
