target_sources(vecto_model PRIVATE
  src/document/spatial.cpp
  src/document/alembic_document.cpp
  src/document/alembic_hierarchy.cpp
  src/evaluation/alembic_sampling.cpp
  src/evaluation/alembic_markers.cpp
  src/evaluation/spatial_scene.cpp
  src/evaluation/spatial_navigation.cpp
  src/tools/spatial_viewport.cpp
)
target_sources(vecto_application PRIVATE
  src/application/alembic_editor.cpp
  src/application/camera_editor.cpp
  src/application/spatial_move_editor.cpp
  src/application/solved_channel_edits.cpp
)
