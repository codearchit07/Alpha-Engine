#pragma once
// =============================================================================
// render/UniformMirror.h  -  keeps the scene program's uniforms replayable on its variants
// =============================================================================
// GL stores uniform values PER PROGRAM. The scene shader now exists as several programs (render/SceneVariants.cpp: full / static / foliage), but
// the renderer uploads the frame's lighting, shadow and fog uniforms once, to the full program. Every glUniform* made while the full program is
// current is therefore also recorded here; SceneVariants_use() replays what changed since a variant last ran, by uniform NAME.
// This header redefines glUseProgram / glUniform* for every file that includes it AFTER the GL headers (RenderInternal.h, LightSystem.cpp):
// they call the wrappers below, which forward to GL and record. UniformMirror's own implementation (SceneVariants.cpp) sees the real functions.
#include <GLES2/gl2.h>

namespace UniformMirror {
void setMaster(GLuint prog);                     // the program whose uniform writes are recorded (the full scene program); clears the records
void use(GLuint prog);                           // glUseProgram + remembers which program is current
void f1(GLint l, GLfloat v);
void i1(GLint l, GLint v);
void f2(GLint l, GLfloat a, GLfloat b);
void f3(GLint l, GLfloat a, GLfloat b, GLfloat c);
void f4(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d);
void fv3(GLint l, GLsizei count, const GLfloat* p);
void fv4(GLint l, GLsizei count, const GLfloat* p);
void m4(GLint l, GLsizei count, GLboolean transpose, const GLfloat* p);
}

#ifndef UNIFORM_MIRROR_IMPL
#  define glUseProgram(p)               UniformMirror::use(p)
#  define glUniform1f(l, v)             UniformMirror::f1(l, v)
#  define glUniform1i(l, v)             UniformMirror::i1(l, v)
#  define glUniform2f(l, a, b)          UniformMirror::f2(l, a, b)
#  define glUniform3f(l, a, b, c)       UniformMirror::f3(l, a, b, c)
#  define glUniform4f(l, a, b, c, d)    UniformMirror::f4(l, a, b, c, d)
#  define glUniform3fv(l, n, p)         UniformMirror::fv3(l, n, p)
#  define glUniform4fv(l, n, p)         UniformMirror::fv4(l, n, p)
#  define glUniformMatrix4fv(l, n, t, p) UniformMirror::m4(l, n, t, p)
#endif
