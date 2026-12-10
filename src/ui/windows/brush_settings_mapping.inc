  const core::BrushMapping* mappingValue(const core::AppearanceEntry& entry,const std::string& mapping) const;
  core::ActionResult editCurve(const std::string& mapping,const std::vector<core::SplineProfilePoint>& points,bool streaming);
  SplineProfileEditor* mappingCurve(QWidget* parent,const QString& label,const std::string& mapping);
  void mappingInputs(QVBoxLayout* layout,QWidget* panel,const std::string& mapping);
  void mappingNoiseSettings(QVBoxLayout* layout,QWidget* panel,const std::string& mapping,bool variation);
