#pragma once

#include <cstddef>
#include <string>

#include "FyxaSkills.h"

// Fyxa's guides and docs, baked into Studio when it's built (CMakeLists.txt makes
// FyxaDocsData.h from assets/fyxa), so a downloaded Studio has them too.
namespace FyxaBuiltinDocs {
// One file by its repository path, like "docs/engine/VEHICLE_SPAWNING.md".
bool read(const std::string& path, std::string& out);
// Every guide in assets/fyxa/skills: {"obby", "# Obby: ..."}.
FyxaSkills::BuiltIn skills();
// How many files are baked in (0 on phones and the web Player).
std::size_t count();
}
