target_sources(vecto_model PRIVATE
  src/document/copied_custom_properties.cpp
  src/document/preset_input_codec.cpp
  src/document/preset_default_codec.cpp
  src/document/preset_fallback_resources.cpp
  src/document/preset_input_references.cpp
  src/document/document_transfer.cpp
)
target_sources(vecto_application PRIVATE
  src/application/setup_package.cpp
  src/application/automation_preset_inputs.cpp
  src/application/native_asset.cpp
  src/application/native_asset_kind.cpp
  src/application/native_asset_editor.cpp
  src/application/setup_interface.cpp
  src/application/setup_mapping.cpp
  src/application/asset_library_edit.cpp
  src/application/asset_library.cpp
  src/application/asset_library_tags.cpp
  src/application/image_tagger.cpp
  src/application/matte_segmentation.cpp
  src/application/tracking_auto_masks.cpp
  src/application/depth_ai_estimator.cpp
  src/application/dense_matcher_worker.cpp
  src/application/feature_matcher_worker.cpp
  src/application/voice_g2p.cpp
  src/application/voice_speech.cpp
  src/application/graph_cut_segmentation.cpp
  src/application/smart_pixel_selection.cpp
  src/application/smart_pixel_selection_edges.cpp
  src/application/refine_edge.cpp
  src/application/asset_library_archive.cpp
  src/application/asset_library_exchange.cpp
  src/application/asset_query.cpp
  src/application/asset_palette.cpp
  src/application/asset_library_folders.cpp
  src/application/asset_library_packs.cpp
  src/application/asset_pack_catalog.cpp
)
if(WIN32)
  target_sources(vecto_application PRIVATE src/application/depth_ai_process_win.cpp)
else()
  target_sources(vecto_application PRIVATE src/application/depth_ai_process_posix.cpp)
endif()
target_include_directories(vecto_application SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/external/onnxruntime")
target_link_libraries(vecto_application PRIVATE ${CMAKE_DL_LIBS})
