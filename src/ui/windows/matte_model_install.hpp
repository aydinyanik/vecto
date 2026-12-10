#pragma once
#include <functional>
class QWidget;

namespace vecto::ui::windows {
// Refine Matte Scribbles' optional AI segmentation model (SAM 2.1 Small), kept
// in the optional AI storage beside the asset-tagging runtime.
[[nodiscard]] bool matte_segmentation_model_available();
// Points the segmenter at the installed model; a no-op when none is installed.
void configure_matte_segmentation_from_storage();
// Asks first, then downloads with a cancellable progress dialog. `finished` runs
// on the UI thread with whether the model is now installed.
void install_matte_segmentation_model_interactively(QWidget* parent, std::function<void(bool)> finished);

// The Motion Tracker's Auto Masks models (D-FINE S, the sky model and SAM 2.1 Small), in the same
// storage. Configure points the analysis at them (and SAM at its model); a no-op when not installed.
[[nodiscard]] bool tracking_mask_models_available();
void configure_tracking_mask_models_from_storage();
// Asks first, then downloads what is missing with a cancellable progress dialog.
void install_tracking_mask_models_interactively(QWidget* parent, std::function<void(bool)> finished);
} // namespace vecto::ui::windows
