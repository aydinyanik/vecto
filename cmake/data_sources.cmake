# DATA-001: Data Sources (docs/features/data-sources.md): CSV/TSV sources, the Data Table and
# Text to Choice nodes and Link to Data Source. DATA-002a: the Data Source Field. DATA-002b:
# Text Field targets and per-clone text. DATA-003: file names in cells, the session image cache
# and Image Source per clone.
target_sources(vecto_model PRIVATE
  src/document/data_table.cpp
  src/document/data_table_parse.cpp
  src/document/data_json.cpp
  src/document/data_cell_conversion.cpp
  src/document/data_source.cpp
  src/document/data_source_codec.cpp
  src/document/data_table_store.cpp
  src/document/data_image_cache.cpp
  src/document/data_image_files.cpp
  src/document/data_url.cpp
  src/document/data_link.cpp
  src/document/data_source_field.cpp
  src/document/text_field_targets.cpp
  src/document/node_graph_data_sockets.cpp
  src/evaluation/node_graph_data.cpp
  src/evaluation/data_table_evaluator.cpp
  src/evaluation/data_source_field_sampler.cpp
  src/evaluation/text_field_sampling.cpp
  src/evaluation/image_source_sampling.cpp)
target_sources(vecto_application PRIVATE
  src/application/data_source_commands.cpp
  src/application/data_source_field_link.cpp)
