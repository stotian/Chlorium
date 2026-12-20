#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <GL/glew.h>
#include "renderer/ContextEpoch.hpp"

// The SDK's GLEW predates glObjectLabel. Use the same context-aware resolver
// as the real Buffer epoch checks. All storage and transfers use the driver.
#ifndef GL_BUFFER
#define GL_BUFFER 0x82e0
#endif
#ifndef glObjectLabel
inline void glObjectLabel(GLenum kind, GLuint id, GLsizei length, const char* text) {
    chlorium::research::gl::labelObject(kind, id, length, text);
}
#endif
