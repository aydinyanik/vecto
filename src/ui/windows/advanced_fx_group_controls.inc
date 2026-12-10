// Branch controls reuse the normal effect edit, animation and scrub transaction paths.
QWidget* fx_group_controls_{};
QWidget* group_behavior_controls_{};
QComboBox *group_input_{}, *group_composition_{}, *effect_output_{}, *group_membership_{};
QLineEdit* group_name_{};
vecto::ui::ScrubbableDoubleSpinBox* group_opacity_{};
// FX Graph cards share the group settings; Edit Graph opens the Node Graph editor, and the
// controls the graph exposes follow it.
AttributeGroupTitle* group_title_{};
QPushButton *edit_fx_graph_{}, *ungroup_{};
class FxGraphControls* fx_graph_controls_{};

void setup_fx_groups(QVBoxLayout* root);

void refresh_fx_groups();

// Wrap Edges (Compositing tab): edits every selected FX that can wrap, whatever its type.
QComboBox* wrap_edges_{};
QWidget* wrap_edges_row_{};

std::vector<core::EffectSelection> wrap_edges_targets() const;

void setup_wrap_edges(QVBoxLayout* layout);

void refresh_wrap_edges();

// Seamless noise and grain act only on FX of objects inside a Pattern.
bool selection_inside_pattern(core::EffectType type) const;

// Film Grain's Seamless row: shown inside a Pattern, where it replaces Mapping.
MixedStateCheckBox* grain_seamless_{};
QWidget* grain_seamless_row_{};

void refresh_grain_seamless();
