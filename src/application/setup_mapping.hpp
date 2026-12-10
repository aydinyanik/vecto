#pragma once
#include "vecto/application/setup_interface.hpp"
#include "vecto/core/node_graph.hpp"
namespace vecto::application {
void validate_setup_mapping(const SetupWidget&, std::size_t, core::AnimationValueType);
void apply_setup_mapping(const core::Document&, core::NodeGraphTag&, const core::Uuid& curve, const core::Uuid& read,
                         const core::Uuid& source, const SetupWidget&, const SetupMapping&);
void write_setup_mapping(std::ostream&, const SetupMapping&);
SetupMapping read_setup_mapping(std::istream&);
}
