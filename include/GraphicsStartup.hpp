#pragma once

#include <string_view>

bool IsSoftwareRenderer(std::string_view renderer);
// Called before any GLFW/EGL initialization. Returns a probe exit code, or -1
// for normal startup after hardware selection.
int PrepareGraphicsStartup(int argc, char** argv);
void ReportGraphicsRenderer();
