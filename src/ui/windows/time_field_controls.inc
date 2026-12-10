  bool time_frames_{}; // Display units, never an authored/animated parameter.

  std::optional<NumberSpec> time_number_spec(std::string_view id, double scale) const;

  template<class Build> void time_pair(QFormLayout& form, Build&& build) {
    auto* row = new QWidget(form.parentWidget());
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0); layout->setSpacing(8);
    auto* left = new QFormLayout; auto* right = new QFormLayout;
    left->setContentsMargins(0, 0, 0, 0); right->setContentsMargins(0, 0, 0, 0);
    left->setSpacing(4); right->setSpacing(4);
    left->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    right->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->addLayout(left, 1); layout->addLayout(right, 1);
    build(*left, *right); form.addRow(row);
  }

  void build_time_field(QFormLayout& form, const core::Uuid& owner);
