#pragma once
// =============================================================================
// render/ShaderSource.h  -  loads a shader file from res://shaders and resolves its  #include "file.glsl"  lines
// =============================================================================
// GLSL ES 1.00 has no #include. Scene programs share code (cascaded shadows, tone mapping, point lights) through assets/shaders/*.glsl chunks,
// spliced in here at load time (plain text substitution, not a compile-time switch). Nesting is limited to 4 levels.
#include <string>

// Returns the resolved source, or an empty string when `path` (or an included file) cannot be read.
std::string ShaderSource_load(const char* path);
