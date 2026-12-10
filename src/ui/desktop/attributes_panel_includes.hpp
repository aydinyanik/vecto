#pragma once
#include "../windows/motion_tracker_controls.hpp"
// Headers of the attribute pages, shared by the AttributesPanel sources.
#ifdef VECTO_ALEMBIC
#include "../windows/alembic_controls.hpp"
#endif
#include "../windows/animation_field_surface.hpp"
#include "../windows/animation_clip_controls.hpp"
#include "../windows/animation_layer_controls.hpp"
#include "../windows/animation_track_controls.hpp"
#include "../windows/artboard_manager_controls.hpp"
#include "../windows/cloner_controls.hpp"
#include "../windows/composition_controls.hpp"
#include "../windows/effector_field_controls.hpp"
#include "../windows/generate_controls.hpp"
#include "../windows/modifier_input_controls.hpp"
#ifdef VECTO_LINKED_IMAGES
#include "../windows/image_controls.hpp"
#endif
#include "../windows/instance_controls.hpp"
#include "../windows/layout_controls.hpp"
#include "../windows/node_fx_controls.hpp"
#include "../windows/paint_layer_controls.hpp"
#include "../windows/physics_controls.hpp"
#include "../windows/physics_force_controls.hpp"
#include "../windows/hinge_controls.hpp"
#include "../windows/solid_controls.hpp"
#include "../windows/mask_object_controls.hpp"
#include "../windows/null_object_controls.hpp"
#include "../windows/character_page.hpp"
#include "../windows/scan_cleanup_controls.hpp"
#include "../windows/scan_registration_dialog.hpp"
#include "../windows/layer_3d_controls.hpp"
#include "../windows/layer_3d_export_controls.hpp"
#include "../windows/point_cloud_controls.hpp"
#include "../windows/point_generator_controls.hpp"
#include "../windows/point_selection_tag_controls.hpp"
#include "../windows/constraint_tag_controls.hpp"
#include "../windows/product_canvas.hpp"
#include "../windows/slice001_controls.hpp"
#include "../windows/slice002_controls.hpp"
#include "../windows/slice003_controls.hpp"
#include "../windows/slice004_controls.hpp"
#include "../windows/slice005_controls.hpp"
#include "../windows/idle_prebuilder.hpp"
#include "vecto/application/workspace.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTabBar>
#include <QtWidgets/QTabWidget>

#include <algorithm>
