// Included inside AdvancedEffectControls. All five existing per-channel values
// retain their typed animation addresses and shared numeric transaction path.
void setup_levels(QVBoxLayout* color_layout);

void refresh_levels_presentation();

void reset_levels(bool all);

LevelsRangeEditor *levels_input_range_{}, *levels_output_range_{};
HistogramControls* levels_histogram_{};
