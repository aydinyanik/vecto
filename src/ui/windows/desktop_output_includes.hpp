#pragma once
#include "lottie_export_window.hpp"
#ifdef VECTO_ALEMBIC
#include "alembic_controls.hpp"
#endif
#ifdef VECTO_LINKED_IMAGES
#include "image_controls.hpp"
#ifdef VECTO_SCREEN_RECORDING
#include "recording_panel.hpp"
#endif
#include "output_panel.hpp"
#include "svg_import_dialog.hpp"
#include <QtCore/QMimeData>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#endif
