#pragma once
#include <iosfwd>
#include <string>
namespace vecto::core {
struct Json;
struct GroupIntent;
bool read_group_geometry(const Json&, GroupIntent&, std::string& error);
void write_dimension(std::ostream&, const GroupIntent&);
}
